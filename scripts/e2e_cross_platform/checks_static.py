"""Comment/string-aware static, boundary, portability, HarmonyOS, and CI checks."""

from __future__ import annotations

import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time
from typing import Any, Dict, List, Optional, Sequence, Tuple
import xml.etree.ElementTree as ET

from . import fixtures
from .models import CaseResult, RunContext, TestCaseSpec, TestStatus, make_result


SOURCE_EXTENSIONS = {".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx", ".inl", ".mm", ".m"}
HEADER_EXTENSIONS = {".h", ".hh", ".hpp", ".hxx", ".inl"}

# Match raw strings, double/single quoted strings, and C/C++ comments while preserving newlines.
_CPP_LEXEME_RE = re.compile(
    r'R"(?P<delimiter>[^\s()\\]{0,16})\(.*?\)(?P=delimiter)"'
    r'|"(?:\\.|[^"\\])*"'
    r"|'(?:\\.|[^'\\])*'"
    r"|//[^\n]*"
    r"|/\*.*?\*/",
    re.DOTALL,
)
_CPP_INCLUDE_RE = re.compile(r'^[ \t]*#[ \t]*include[ \t]*[<"]([^>"\n]+)[>"]', re.MULTILINE)
_CJK_RE = re.compile(r"[\u3400-\u4DBF\u4E00-\u9FFF\uF900-\uFAFF]")
_QSTRINGLITERAL_RE = re.compile(r'QStringLiteral\(\s*((?:"(?:\\.|[^"\\])*"\s*)+)\)', re.DOTALL)


def strip_cpp(
    text: str,
    keep_strings: bool = False,
    keep_raw_strings: Optional[bool] = None,
) -> str:
    """Strip C/C++ comments (and optionally string/raw-string literals) preserving newlines."""
    if keep_raw_strings is None:
        keep_raw_strings = keep_strings

    def _replace(match: re.Match) -> str:
        val = match.group(0)
        if val.startswith(("//", "/*")):
            return re.sub(r"[^\n]", " ", val)
        if val.startswith('R"'):
            return val if keep_raw_strings else re.sub(r"[^\n]", " ", val)
        if keep_strings:
            return val
        return re.sub(r"[^\n]", " ", val)

    return _CPP_LEXEME_RE.sub(_replace, text)


def strip_cmake_comments(text: str) -> str:
    """Strip CMake #[[...]] bracket comments and # line comments outside quotes."""
    out: List[str] = []
    i = 0
    n = len(text)
    in_quote = False
    while i < n:
        ch = text[i]
        if in_quote:
            out.append(ch)
            if ch == "\\" and i + 1 < n:
                out.append(text[i + 1])
                i += 2
                continue
            if ch == '"':
                in_quote = False
            i += 1
            continue
        if ch == '"':
            in_quote = True
            out.append(ch)
            i += 1
            continue
        if ch == "#":
            if text.startswith("#[[", i):
                end = text.find("]]", i + 3)
                if end == -1:
                    end = n
                else:
                    end += 2
                out.append(re.sub(r"[^\n]", " ", text[i:end]))
                i = end
                continue
            end = text.find("\n", i)
            if end == -1:
                end = n
            out.append(" " * (end - i))
            i = end
            continue
        out.append(ch)
        i += 1
    return "".join(out)


def parse_json5(text: str) -> Any:
    """Pure Python 3.9+ JSON5 parser supporting comments, trailing commas, and unquoted keys."""
    # Strip // and /* */ comments outside strings first, normalizing single-quoted strings to double-quoted.
    cleaned: List[str] = []
    i = 0
    n = len(text)
    quote_char: Optional[str] = None
    while i < n:
        ch = text[i]
        if quote_char is not None:
            if ch == "\\" and i + 1 < n:
                nxt = text[i + 1]
                if quote_char == "'":
                    if nxt == "'":
                        cleaned.append("'")
                    elif nxt == '"':
                        cleaned.append('\\"')
                    else:
                        cleaned.append("\\" + nxt)
                else:
                    cleaned.append("\\" + nxt)
                i += 2
                continue
            if ch == quote_char:
                cleaned.append('"')
                quote_char = None
                i += 1
                continue
            if quote_char == "'" and ch == '"':
                cleaned.append('\\"')
                i += 1
                continue
            cleaned.append(ch)
            i += 1
            continue
        if ch in ('"', "'"):
            quote_char = ch
            cleaned.append('"')
            i += 1
            continue
        if text.startswith("//", i):
            end = text.find("\n", i)
            if end == -1:
                break
            cleaned.append("\n")
            i = end + 1
            continue
        if text.startswith("/*", i):
            end = text.find("*/", i + 2)
            if end == -1:
                raise ValueError("Unterminated block comment in JSON5")
            cleaned.append("\n" * text[i:end].count("\n"))
            i = end + 2
            continue
        cleaned.append(ch)
        i += 1

    if quote_char is not None:
        raise ValueError("Unterminated string in JSON5")

    no_comments = "".join(cleaned)
    # Remove trailing commas before } or ] outside strings.
    out: List[str] = []
    i = 0
    n = len(no_comments)
    in_str = False
    while i < n:
        ch = no_comments[i]
        if in_str:
            out.append(ch)
            if ch == "\\" and i + 1 < n:
                out.append(no_comments[i + 1])
                i += 2
                continue
            if ch == '"':
                in_str = False
            i += 1
            continue
        if ch == '"':
            in_str = True
            out.append(ch)
            i += 1
            continue
        if ch == ",":
            j = i + 1
            while j < n and no_comments[j] in " \t\r\n":
                j += 1
            if j < n and no_comments[j] in ("}", "]"):
                i += 1
                continue
        out.append(ch)
        i += 1

    normalized = "".join(out)
    # Quote bare identifier object keys if present outside strings.
    key_fixed: List[str] = []
    i = 0
    n = len(normalized)
    in_str = False
    while i < n:
        ch = normalized[i]
        if in_str:
            key_fixed.append(ch)
            if ch == "\\" and i + 1 < n:
                key_fixed.append(normalized[i + 1])
                i += 2
                continue
            if ch == '"':
                in_str = False
            i += 1
            continue
        if ch == '"':
            in_str = True
            key_fixed.append(ch)
            i += 1
            continue
        if ch in ("{", ","):
            key_fixed.append(ch)
            j = i + 1
            while j < n and normalized[j] in " \t\r\n":
                key_fixed.append(normalized[j])
                j += 1
            m = re.match(r"([A-Za-z_$][A-Za-z0-9_$-]*)\s*:", normalized[j:])
            if m:
                key_fixed.append(f'"{m.group(1)}":')
                i = j + len(m.group(0))
                continue
            i = j
            continue
        key_fixed.append(ch)
        i += 1

    return json.loads("".join(key_fixed))


def validate_yaml_workflow(text: str) -> Tuple[bool, List[str], Dict[str, Any]]:
    """Lightweight pure-stdlib YAML structural parser for GitHub Actions workflows."""
    errors: List[str] = []
    lines = text.splitlines()
    top_keys: Dict[str, Any] = {}
    jobs: Dict[str, Dict[str, Any]] = {}
    in_jobs = False
    jobs_indent = -1
    current_job: Optional[str] = None
    current_job_indent = -1

    for lineno, raw in enumerate(lines, start=1):
        if "\t" in raw[: len(raw) - len(raw.lstrip("\t "))]:
            errors.append(f"Line {lineno}: tab indentation forbidden in YAML")
            continue
        stripped = raw.strip()
        if not stripped or stripped.startswith("#"):
            continue
        indent = len(raw) - len(raw.lstrip(" "))
        if stripped.startswith("- "):
            continue
        if ":" not in stripped:
            # Allow multi-line scalar lines under indented blocks
            if indent == 0:
                errors.append(f"Line {lineno}: unexpected non-mapping top-level line: {stripped}")
            continue

        key = stripped.split(":", 1)[0].strip().strip("'\"")
        val = stripped.split(":", 1)[1].strip()
        if indent == 0:
            in_jobs = key == "jobs"
            jobs_indent = 0 if in_jobs else -1
            current_job = None
            top_keys[key] = val
        elif in_jobs:
            if current_job is None or indent <= current_job_indent:
                if indent > jobs_indent:
                    current_job = key
                    current_job_indent = indent
                    jobs[current_job] = {"raw_lines": []}
            elif indent > current_job_indent and current_job is not None:
                jobs[current_job]["raw_lines"].append(stripped)
                if key == "runs-on":
                    jobs[current_job]["runs-on"] = val
                elif key == "needs":
                    jobs[current_job]["needs"] = val

    if not top_keys:
        errors.append("Empty YAML workflow")
    if "jobs" not in top_keys or not jobs:
        errors.append("Workflow missing 'jobs' mapping")
    return len(errors) == 0, errors, {"top": top_keys, "jobs": jobs}


def check_dependency_boundaries_tree(repo_root: Path) -> Tuple[bool, List[str]]:
    """Check C/C++ #include dependency boundaries matching scripts/check-dependencies.py."""
    policy_path = repo_root / "cmake" / "dependency-boundaries.json"
    if not policy_path.is_file():
        return False, ["Missing cmake/dependency-boundaries.json"]
    policy = json.loads(policy_path.read_text(encoding="utf-8"))
    layers = policy.get("layers", {})
    exceptions = policy.get("exceptions", [])
    errors: List[str] = []
    if exceptions:
        errors.append(f"Production policy must have empty exceptions[], found {len(exceptions)}")

    files: List[Path] = []
    for spec in layers.values():
        layer_root = repo_root / spec["root"]
        if not layer_root.is_dir():
            continue
        for p in sorted(layer_root.rglob("*")):
            if p.is_file() and p.suffix.lower() in SOURCE_EXTENSIONS:
                files.append(p)

    by_name: Dict[str, List[Path]] = {}
    for p in files:
        by_name.setdefault(p.name, []).append(p)

    resolved_root = repo_root.resolve()

    def rel(p: Path) -> str:
        return p.resolve().relative_to(resolved_root).as_posix()

    def owner(p: Path) -> Tuple[Optional[str], Optional[str]]:
        try:
            r = rel(p)
        except ValueError:
            return None, None
        for lname, spec in layers.items():
            lroot = spec["root"]
            if r == lroot or r.startswith(lroot + "/"):
                own = "/".join(r.split("/")[:2]) if lname == "plugins" else lroot
                return lname, own
        return None, None

    def resolve_inc(source: Path, inc: str) -> List[Path]:
        inc_norm = inc.replace("\\", "/")
        for spec in layers.values():
            prefix = spec.get("headers", "")
            if prefix and inc_norm.startswith(prefix + "/"):
                return [resolved_root / spec["root"] / "include" / inc_norm]
        candidates = [source.parent / inc_norm, resolved_root / inc_norm]
        _, own = owner(source)
        if own:
            candidates.extend([resolved_root / own / folder / inc_norm for folder in ("src", "include")])
        for cand in candidates:
            if cand.is_file():
                return [cand.resolve()]
        return by_name.get(Path(inc_norm).name, [])

    for src in files:
        layer, own = owner(src)
        if layer in (None, "tests"):
            continue
        r = rel(src)
        cleaned = strip_cpp(src.read_text(encoding="utf-8-sig", errors="replace"), keep_strings=True)
        for m in _CPP_INCLUDE_RE.finditer(cleaned):
            inc = m.group(1)
            line = cleaned.count("\n", 0, m.start()) + 1
            if layer == "shell" and re.match(r"Q[A-Z]|Qt[A-Za-z0-9]*/", inc):
                errors.append(f"{r}:{line}: Shell must not include Qt ({inc})")
            for target in resolve_inc(src, inc):
                dep_layer, dep_own = owner(target)
                if not dep_layer:
                    continue
                target_rel = rel(target)
                public = target_rel.startswith(dep_own + "/include/")
                same_owner = own == dep_own
                if not same_owner and (dep_layer not in layers[layer]["allows"] or not public):
                    errors.append(f"{r}:{line}: forbidden include {inc} ({own} -> {target_rel})")
                elif same_owner and r.startswith(own + "/include/") and not public:
                    errors.append(f"{r}:{line}: public header exposes private header {inc}")

    return len(errors) == 0, sorted(set(errors))


def validate_translations_tree(repo_root: Path) -> Tuple[bool, List[str]]:
    """Pure Python translation catalog & CJK QStringLiteral validator mirroring verify-translations.ps1."""
    ts_path = repo_root / "translations" / "januspic_en_US.ts"
    if not ts_path.is_file():
        return False, ["Missing translations/januspic_en_US.ts"]
    raw_catalog = ts_path.read_text(encoding="utf-8-sig")
    try:
        root_xml = ET.fromstring(raw_catalog)
    except ET.ParseError as exc:
        return False, [f"Invalid XML in {ts_path}: {exc}"]

    if root_xml.attrib.get("language") != "en_US" or root_xml.attrib.get("sourcelanguage") != "zh_CN":
        return False, ["Unexpected TS language/sourcelanguage attributes"]

    failures: List[str] = []
    if re.search(r'<message\s+id="[^"]*(?:\r?\n)[^"]*"', raw_catalog, re.DOTALL):
        failures.append("translation IDs must not contain raw line breaks")

    messages = root_xml.findall(".//message")
    if len(messages) < 1000:
        failures.append(f"catalog unexpectedly contains only {len(messages)} messages (<1000)")

    token_patterns = {
        "Qt placeholders": re.compile(r"%(?:L\d+|\d+|n)"),
        "HTML tags": re.compile(r"</?[A-Za-z][^>]*>"),
        "brace tokens": re.compile(r"\{[A-Za-z0-9_.-]+\}"),
        "CLI options": re.compile(r"(?<![A-Za-z0-9_-])--[A-Za-z][A-Za-z0-9-]*"),
    }

    def msg_source(elem: ET.Element) -> str:
        if "id" in elem.attrib:
            return elem.attrib["id"]
        src_el = elem.find("source")
        return (src_el.text or "") if src_el is not None else ""

    def sig(text: str, pat: re.Pattern) -> Tuple[str, ...]:
        return tuple(sorted(pat.findall(text)))

    for msg in messages:
        src = msg_source(msg)
        tr_el = msg.find("translation")
        label = src[:70] + ("..." if len(src) > 70 else "")
        if tr_el is None:
            failures.append(f"missing translation node: {label}")
            continue
        tr_type = tr_el.attrib.get("type", "")
        if tr_type in ("unfinished", "obsolete", "vanished"):
            failures.append(f"non-release translation ({tr_type}): {label}")
            continue
        variants = tr_el.findall("numerusform") or [tr_el]
        for var in variants:
            translated = "".join(var.itertext())
            if not translated.strip():
                failures.append(f"empty translation: {label}")
                continue
            if _CJK_RE.search(translated):
                failures.append(f"Chinese text remains in English translation: {label}")
            for pname, pat in token_patterns.items():
                if sig(src, pat) != sig(translated, pat):
                    failures.append(f"{pname} differ: {label}")

    glossary = {
        "文件": "File",
        "图片": "Images",
        "主题": "Theme",
        "适应窗口": "Fit to Window",
        "黑白": "Black & White",
        "棕褐": "Sepia",
        "暖色": "Warm",
        "冷色": "Cool",
        "高对比": "High Contrast",
        "反相": "Invert",
    }
    by_source: Dict[str, List[ET.Element]] = {}
    for msg in messages:
        by_source.setdefault(msg_source(msg), []).append(msg)
    for zh, expected_en in glossary.items():
        matched = by_source.get(zh, [])
        if not matched:
            failures.append(f"required glossary entry is missing: {zh}")
            continue
        for msg in matched:
            tr_el = msg.find("translation")
            actual = "".join(tr_el.itertext()) if tr_el is not None else ""
            if actual != expected_en:
                failures.append(f"glossary mismatch: {zh} => '{actual}' (expected '{expected_en}')")

    for src_dir in ("app", "base", "core", "plugin-sdk", "ui-kit", "ui", "plugins"):
        base = repo_root / src_dir
        if not base.is_dir():
            continue
        for p in sorted(base.rglob("*")):
            if not p.is_file() or p.suffix.lower() not in (".cpp", ".h"):
                continue
            raw = p.read_text(encoding="utf-8-sig", errors="replace")
            cleaned = strip_cpp(raw, keep_strings=True)
            for m in _QSTRINGLITERAL_RE.finditer(cleaned):
                if _CJK_RE.search(m.group(1)):
                    line = cleaned.count("\n", 0, m.start()) + 1
                    rel = p.relative_to(repo_root).as_posix()
                    failures.append(f"untranslated CJK QStringLiteral: {rel}:{line}")

    return len(failures) == 0, failures


def scan_portability_leaks(
    repo_root: Path,
    subdirs: Sequence[str],
    forbidden_patterns: Sequence[Tuple[str, str]],
    include_headers_only: bool = False,
    exclude_platform_dirs: bool = True,
) -> List[str]:
    """Scan C/C++ files outside platform/ dirs with comment & string-literal awareness."""
    hits: List[str] = []
    for sub in subdirs:
        base = repo_root / sub
        if not base.is_dir():
            continue
        for p in sorted(base.rglob("*")):
            if not p.is_file():
                continue
            ext = p.suffix.lower()
            if include_headers_only:
                if ext not in HEADER_EXTENSIONS:
                    continue
            elif ext not in SOURCE_EXTENSIONS:
                continue
            rel = p.relative_to(repo_root).as_posix()
            if exclude_platform_dirs and "/platform/" in rel:
                continue
            raw = p.read_text(encoding="utf-8-sig", errors="replace")
            # Keep angle/quoted include paths intact when scanning #include lines,
            # while stripping comments, raw strings (e.g. R"(...)"), and non-include string literals.
            no_comments_no_raw = strip_cpp(raw, keep_strings=True, keep_raw_strings=False)
            no_strings = strip_cpp(raw, keep_strings=False)
            raw_lines = no_comments_no_raw.splitlines()
            logical_lines: List[str] = [""] * len(raw_lines)
            i = 0
            while i < len(raw_lines):
                line = raw_lines[i]
                if line.lstrip().startswith("#"):
                    start_idx = i
                    buf = line
                    while buf.rstrip(" \t").endswith("\\") and i + 1 < len(raw_lines):
                        buf = buf.rstrip(" \t")[:-1] + raw_lines[i + 1]
                        i += 1
                    logical_lines[start_idx] = buf
                i += 1
            include_lines = "\n".join(logical_lines)
            for label, regex in forbidden_patterns:
                pat = re.compile(regex, re.MULTILINE)
                if label.startswith(("#include", "#if", "#elif")) or "<" in regex or "#ifdef" in regex or "#if " in regex:
                    m = pat.search(include_lines)
                    if m:
                        line = include_lines.count("\n", 0, m.start()) + 1
                        hits.append(f"{rel}:{line}: forbidden {label} ({m.group(0).strip()})")
                else:
                    m = pat.search(no_strings)
                    if m:
                        line = no_strings.count("\n", 0, m.start()) + 1
                        hits.append(f"{rel}:{line}: forbidden {label} ({m.group(0).strip()})")
    return hits


def _elapsed_ms(start: float) -> float:
    return (time.monotonic() - start) * 1000.0


def _pass(spec: TestCaseSpec, start: float, msg: str, **details: Any) -> CaseResult:
    return make_result(spec, TestStatus.PASS, msg, _elapsed_ms(start), details or None)


def _fail(spec: TestCaseSpec, start: float, msg: str, **details: Any) -> CaseResult:
    return make_result(spec, TestStatus.FAIL, msg, _elapsed_ms(start), details or None)


# ---------------------------------------------------------------------------
# Tier 1 Static Checks (F01 - F15)
# ---------------------------------------------------------------------------


def check_f01_presets(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    presets_path = ctx.repo_root / "CMakePresets.json"
    if not presets_path.is_file():
        return _fail(spec, t0, "Missing CMakePresets.json")
    try:
        data = json.loads(presets_path.read_text(encoding="utf-8"))
    except json.JSONDecodeError as exc:
        return _fail(spec, t0, f"Invalid JSON in CMakePresets.json: {exc}")

    if data.get("version") != 6:
        return _fail(spec, t0, f"Expected CMakePresets version 6, got {data.get('version')}")
    by_name = {p.get("name"): p for p in data.get("configurePresets", []) if isinstance(p, dict)}
    required_win = ("ci-vs-x64", "vs-x64", "ninja-x64-debug", "ninja-x64-release")
    missing_win = [n for n in required_win if n not in by_name]
    if missing_win:
        return _fail(spec, t0, f"Missing preserved Windows presets: {missing_win}")

    required_cross = (
        "linux-x64-debug",
        "linux-x64-release",
        "linux-arm64-release",
        "macos-arm64-release",
        "macos-x64-release",
        "ohos-arm64-release",
    )
    missing_cross = [n for n in required_cross if n not in by_name]
    if missing_cross:
        return _fail(spec, t0, f"Missing cross-platform presets: {missing_cross}")

    missing_cond = [n for n in required_cross if not by_name[n].get("condition")]
    if missing_cond:
        return _fail(spec, t0, f"Cross-platform presets missing OS condition guard: {missing_cond}")

    return _pass(spec, t0, "CMakePresets.json preserves Windows presets and defines conditioned cross-platform presets")


def check_f01_cmake_baseline(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    cmake_path = ctx.repo_root / "CMakeLists.txt"
    helpers_path = ctx.repo_root / "cmake" / "JanusHelpers.cmake"
    if not cmake_path.is_file():
        return _fail(spec, t0, "Missing root CMakeLists.txt")
    root_txt = strip_cmake_comments(cmake_path.read_text(encoding="utf-8"))
    helpers_txt = strip_cmake_comments(helpers_path.read_text(encoding="utf-8")) if helpers_path.is_file() else ""
    combined = root_txt + "\n" + helpers_txt

    missing: List[str] = []
    for token in (
        "JANUS_REQUIRE_EXACT_QT_PATCH",
        "JANUS_ENABLE_QRHI_WIDGET",
        "CXX_VISIBILITY_PRESET",
        "VISIBILITY_INLINES_HIDDEN",
        "CMAKE_MACOSX_RPATH",
        "CMAKE_BUILD_RPATH_USE_ORIGIN",
    ):
        if token not in combined:
            missing.append(token)
    if "$ORIGIN" not in combined or "@loader_path" not in combined:
        missing.append("$ORIGIN/@loader_path RPATH")

    # Check if C:/Qt/ appears outside an if(WIN32) guard
    for m in re.finditer(r"C:/Qt/", root_txt):
        if not _is_inside_win32_cmake_block(root_txt, m.start()):
            missing.append("unguarded C:/Qt/ in CMakeLists.txt")
            break

    if missing:
        return _fail(spec, t0, f"Missing S01 CMake baseline items: {', '.join(missing)}")
    return _pass(spec, t0, "Root CMakeLists.txt and JanusHelpers.cmake enforce visibility, Qt toggles, and RPATH")


_CMAKE_CMP_OPS = {
    "LESS", "GREATER", "EQUAL", "LESS_EQUAL", "GREATER_EQUAL",
    "STRLESS", "STRGREATER", "STREQUAL", "STRLESS_EQUAL", "STRGREATER_EQUAL",
    "VERSION_LESS", "VERSION_GREATER", "VERSION_EQUAL", "VERSION_LESS_EQUAL", "VERSION_GREATER_EQUAL",
    "PATH_LESS", "PATH_GREATER", "PATH_EQUAL", "PATH_LESS_EQUAL", "PATH_GREATER_EQUAL",
    "MATCHES", "IN_LIST", "IS_NEWER_THAN",
}


def _eval_cmake_cond_3val(expr: str, false_vars: set) -> Optional[bool]:
    """Evaluate CMake if() condition in 3-valued logic when variables in ``false_vars`` are False."""
    tokens = re.findall(r'\(|\)|"[^"]*"|[^\s()"]+', expr)
    idx = 0
    n = len(tokens)

    def _or() -> Optional[bool]:
        nonlocal idx
        val = _and()
        while idx < n and tokens[idx].upper() == "OR":
            idx += 1
            rhs = _and()
            if val is True or rhs is True:
                val = True
            elif val is False and rhs is False:
                val = False
            else:
                val = None
        return val

    def _and() -> Optional[bool]:
        nonlocal idx
        val = _not()
        while idx < n and tokens[idx].upper() == "AND":
            idx += 1
            rhs = _not()
            if val is False or rhs is False:
                val = False
            elif val is True and rhs is True:
                val = True
            else:
                val = None
        return val

    def _not() -> Optional[bool]:
        nonlocal idx
        if idx < n and tokens[idx].upper() == "NOT":
            idx += 1
            v = _not()
            if v is True:
                return False
            if v is False:
                return True
            return None
        return _primary()

    def _primary() -> Optional[bool]:
        nonlocal idx
        if idx >= n:
            return None
        tok = tokens[idx]
        if tok == "(":
            idx += 1
            v = _or()
            if idx < n and tokens[idx] == ")":
                idx += 1
            return v
        if tok.upper() == "DEFINED":
            idx += 1
            if idx < n:
                idx += 1
            return None
        if tok.upper() in ("EXISTS", "IS_DIRECTORY", "IS_SYMLINK", "IS_ABSOLUTE", "COMMAND", "POLICY", "TARGET", "TEST"):
            idx += 1
            if idx < n:
                idx += 1
            return None
        idx += 1
        # Consume binary comparison operators (e.g. FOO STREQUAL "BAR") as Unknown
        if idx < n and tokens[idx].upper() in _CMAKE_CMP_OPS:
            idx += 1
            if idx < n:
                idx += 1
            return None
        stripped = tok.strip('"')
        if stripped in false_vars:
            return False
        up = stripped.upper()
        if up in ("1", "ON", "TRUE", "YES"):
            return True
        if up in ("0", "OFF", "FALSE", "NO", "NOTFOUND"):
            return False
        return None

    if not tokens:
        return None
    return _or()


def _cmake_block_stack(cmake_txt: str, pos: int, false_vars: set) -> List[Dict[str, Any]]:
    """Return active CMake if/elseif/else stack at ``pos`` evaluating conditions with ``false_vars``=False."""
    stack: List[Dict[str, Any]] = []
    prefix = cmake_txt[:pos]
    n = len(prefix)
    i = 0
    in_quote = False
    while i < n:
        ch = prefix[i]
        if in_quote:
            if ch == "\\" and i + 1 < n:
                i += 2
                continue
            if ch == '"':
                in_quote = False
            i += 1
            continue
        if ch == '"':
            in_quote = True
            i += 1
            continue
        m = re.match(r"(?<![A-Za-z0-9_])(if|elseif|else|endif)\s*\(", prefix[i:], re.IGNORECASE)
        if m and (i == 0 or prefix[i - 1] in " \t\r\n;"):
            cmd = m.group(1).lower()
            arg_start = i + m.end()
            depth = 1
            j = arg_start
            q2 = False
            while j < n and depth > 0:
                c2 = prefix[j]
                if q2:
                    if c2 == "\\" and j + 1 < n:
                        j += 2
                        continue
                    if c2 == '"':
                        q2 = False
                else:
                    if c2 == '"':
                        q2 = True
                    elif c2 == "(":
                        depth += 1
                    elif c2 == ")":
                        depth -= 1
                        if depth == 0:
                            break
                j += 1
            if depth > 0:
                # `pos` falls inside an if(...) / elseif(...) condition header itself;
                # look ahead in full `cmake_txt` for the closing `)` so `if(WIN32 AND X)` evaluates cleanly.
                n_full = len(cmake_txt)
                while j < n_full and depth > 0:
                    c2 = cmake_txt[j]
                    if q2:
                        if c2 == "\\" and j + 1 < n_full:
                            j += 2
                            continue
                        if c2 == '"':
                            q2 = False
                    else:
                        if c2 == '"':
                            q2 = True
                        elif c2 == "(":
                            depth += 1
                        elif c2 == ")":
                            depth -= 1
                            if depth == 0:
                                break
                    j += 1
                if depth == 0 and cmd in ("if", "elseif"):
                    full_arg = cmake_txt[arg_start:j]
                    v = _eval_cmake_cond_3val(full_arg, false_vars)
                    if cmd == "if":
                        stack.append({
                            "only_when_var_true": (v is False),
                            "prior_taken_when_var_false": v,
                            "mentions_var": any(var in full_arg for var in false_vars),
                        })
                    elif stack:
                        prior = stack[-1]["prior_taken_when_var_false"]
                        stack[-1]["only_when_var_true"] = True if prior is True else (v is False)
                break
            arg_body = prefix[arg_start:j]
            if cmd == "if":
                v = _eval_cmake_cond_3val(arg_body, false_vars)
                stack.append({
                    "only_when_var_true": (v is False),
                    "prior_taken_when_var_false": v,
                    "mentions_var": any(var in arg_body for var in false_vars),
                })
            elif cmd == "elseif":
                if stack:
                    prior = stack[-1]["prior_taken_when_var_false"]
                    if prior is True:
                        stack[-1]["only_when_var_true"] = True
                    else:
                        v = _eval_cmake_cond_3val(arg_body, false_vars)
                        stack[-1]["only_when_var_true"] = (v is False)
                        if prior is True or v is True:
                            stack[-1]["prior_taken_when_var_false"] = True
                        elif prior is False and v is False:
                            stack[-1]["prior_taken_when_var_false"] = False
                        else:
                            stack[-1]["prior_taken_when_var_false"] = None
                    if any(var in arg_body for var in false_vars):
                        stack[-1]["mentions_var"] = True
            elif cmd == "else":
                if stack:
                    stack[-1]["only_when_var_true"] = (stack[-1]["prior_taken_when_var_false"] is True)
            elif cmd == "endif":
                if stack:
                    stack.pop()
            i = j + 1
            continue
        i += 1
    return stack


def _is_inside_win32_cmake_block(cmake_txt: str, pos: int) -> bool:
    """Track CMake if()/elseif()/else()/endif() nesting up to ``pos`` to test Win32-only guard."""
    stack = _cmake_block_stack(cmake_txt, pos, {"WIN32"})
    return any(frame["only_when_var_true"] for frame in stack)


def inspect_cmake_gpl_gating(cmake_txt: str) -> Tuple[bool, str]:
    """Verify JANUS_ENABLE_GPL_PLUGINS gates keybindings and resize via if/else block structure."""
    if not re.search(r"\bJANUS_ENABLE_GPL_PLUGINS\b", cmake_txt):
        return False, "plugins/CMakeLists.txt missing JANUS_ENABLE_GPL_PLUGINS gate"
    gpl_vars = {"JANUS_ENABLE_GPL_PLUGINS"}
    for plugin_name in ("keybindings", "resize"):
        matches = list(re.finditer(rf"(?<![A-Za-z0-9_-]){plugin_name}(?![A-Za-z0-9_-])", cmake_txt))
        if not matches:
            return False, f"plugins/CMakeLists.txt missing {plugin_name} GPL gating"
        for m in matches:
            stack = _cmake_block_stack(cmake_txt, m.start(), gpl_vars)
            # Check if this occurrence is inside an add_subdirectory(...) call on the same statement
            line_start = cmake_txt.rfind("\n", 0, m.start()) + 1
            line_text = cmake_txt[line_start : cmake_txt.find("\n", m.start()) if "\n" in cmake_txt[m.start():] else len(cmake_txt)]
            if re.search(r"\badd_subdirectory\b", line_text, re.IGNORECASE):
                if not any(f["only_when_var_true"] for f in stack):
                    return False, f"plugins/CMakeLists.txt adds {plugin_name} outside JANUS_ENABLE_GPL_PLUGINS=ON block"
            else:
                if not any(f["mentions_var"] for f in stack):
                    return False, f"plugins/CMakeLists.txt references {plugin_name} outside JANUS_ENABLE_GPL_PLUGINS conditional block"
    return True, "plugins/CMakeLists.txt cleanly gates GPL plugins via JANUS_ENABLE_GPL_PLUGINS"


_WIN32_CPP_VARS = {"_WIN32", "WIN32", "_WIN64", "Q_OS_WIN", "Q_OS_WIN32", "Q_OS_WIN64", "Q_OS_WINDOWS"}


def _eval_cpp_cond_3val(expr: str) -> Optional[bool]:
    """Evaluate C/C++ #if expression in 3-valued logic when Win32 macros are undefined/0."""
    tokens = re.findall(r"\|\||&&|==|!=|<=|>=|[()!<>]|[A-Za-z_][A-Za-z0-9_]*|[0-9]+", expr)
    idx = 0
    n = len(tokens)

    def _or() -> Optional[bool]:
        nonlocal idx
        val = _and()
        while idx < n and tokens[idx] == "||":
            idx += 1
            rhs = _and()
            if val is True or rhs is True:
                val = True
            elif val is False and rhs is False:
                val = False
            else:
                val = None
        return val

    def _and() -> Optional[bool]:
        nonlocal idx
        val = _cmp()
        while idx < n and tokens[idx] == "&&":
            idx += 1
            rhs = _cmp()
            if val is False or rhs is False:
                val = False
            elif val is True and rhs is True:
                val = True
            else:
                val = None
        return val

    def _cmp() -> Optional[bool]:
        nonlocal idx
        val = _unary()
        while idx < n and tokens[idx] in ("==", "!=", "<", ">", "<=", ">="):
            op = tokens[idx]
            idx += 1
            rhs = _unary()
            if val is None or rhs is None:
                val = None
            elif op == "==":
                val = (val == rhs)
            elif op == "!=":
                val = (val != rhs)
            else:
                val = None
        return val

    def _unary() -> Optional[bool]:
        nonlocal idx
        if idx < n and tokens[idx] == "!":
            idx += 1
            v = _unary()
            if v is True:
                return False
            if v is False:
                return True
            return None
        return _primary()

    def _primary() -> Optional[bool]:
        nonlocal idx
        if idx >= n:
            return None
        tok = tokens[idx]
        if tok == "(":
            idx += 1
            v = _or()
            if idx < n and tokens[idx] == ")":
                idx += 1
            return v
        if tok == "defined":
            idx += 1
            if idx < n and tokens[idx] == "(":
                idx += 1
                sym = tokens[idx] if idx < n else ""
                if idx < n:
                    idx += 1
                if idx < n and tokens[idx] == ")":
                    idx += 1
            else:
                sym = tokens[idx] if idx < n else ""
                if idx < n:
                    idx += 1
            return False if sym in _WIN32_CPP_VARS else None
        idx += 1
        if tok in _WIN32_CPP_VARS:
            return False
        if tok == "0":
            return False
        if tok == "1":
            return True
        return None

    if not tokens:
        return None
    return _or()


def _is_inside_win32_cpp_block(cleaned_cpp: str, pos: int) -> bool:
    """Track #if/#ifdef/#ifndef/#elif/#else/#endif nesting up to ``pos`` for Win32-only guards."""
    raw_lines = cleaned_cpp.splitlines(keepends=True)
    logical_lines: List[Tuple[int, str]] = []
    offset = 0
    buf = ""
    buf_start = 0
    continuing = False
    for raw_line in raw_lines:
        if not continuing:
            buf_start = offset
            buf = ""
        line_no_eol = raw_line.rstrip("\r\n")
        if line_no_eol.endswith("\\"):
            buf += line_no_eol[:-1] + " "
            continuing = True
        else:
            buf += line_no_eol
            logical_lines.append((buf_start, buf))
            continuing = False
        offset += len(raw_line)
    if continuing:
        logical_lines.append((buf_start, buf))

    stack: List[Dict[str, Any]] = []
    for lstart, ltext in logical_lines:
        if lstart >= pos:
            break
        m = re.match(r"^[ \t]*#[ \t]*(if|ifdef|ifndef|elif|else|endif)\b(.*)$", ltext)
        if not m:
            continue
        dir_name = m.group(1)
        expr = m.group(2).strip()
        if dir_name == "ifdef":
            sym = expr.split()[0] if expr.split() else ""
            v: Optional[bool] = False if sym in _WIN32_CPP_VARS else None
            stack.append({"win32_only": (v is False), "prior_taken_non_win32": v})
        elif dir_name == "ifndef":
            sym = expr.split()[0] if expr.split() else ""
            v = True if sym in _WIN32_CPP_VARS else None
            stack.append({"win32_only": (v is False), "prior_taken_non_win32": v})
        elif dir_name == "if":
            v = _eval_cpp_cond_3val(expr)
            stack.append({"win32_only": (v is False), "prior_taken_non_win32": v})
        elif dir_name == "elif":
            if stack:
                prior = stack[-1]["prior_taken_non_win32"]
                if prior is True:
                    stack[-1]["win32_only"] = True
                else:
                    v = _eval_cpp_cond_3val(expr)
                    stack[-1]["win32_only"] = (v is False)
                    if prior is True or v is True:
                        stack[-1]["prior_taken_non_win32"] = True
                    elif prior is False and v is False:
                        stack[-1]["prior_taken_non_win32"] = False
                    else:
                        stack[-1]["prior_taken_non_win32"] = None
        elif dir_name == "else":
            if stack:
                stack[-1]["win32_only"] = (stack[-1]["prior_taken_non_win32"] is True)
        elif dir_name == "endif":
            if stack:
                stack.pop()
    return any(frame["win32_only"] for frame in stack)


def check_f01_wic_win32_gating(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    core_cmake = ctx.repo_root / "core" / "CMakeLists.txt"
    root_cmake = ctx.repo_root / "CMakeLists.txt"
    if not core_cmake.is_file():
        return _fail(spec, t0, "Missing core/CMakeLists.txt")
    for cm_path in (core_cmake, root_cmake):
        if not cm_path.is_file():
            continue
        cmake_txt = strip_cmake_comments(cm_path.read_text(encoding="utf-8"))
        for m in re.finditer(r"\bwindowscodecs\b", cmake_txt):
            if not _is_inside_win32_cmake_block(cmake_txt, m.start()):
                return _fail(spec, t0, f"{cm_path.name} links windowscodecs without WIN32 guard")

    # Check non-platform core/ and worker/ sources for unguarded <windows.h>
    filtered_leaks: List[str] = []
    win_inc_re = re.compile(r'^[ \t]*#[ \t]*include[ \t]*[<"]windows\.h[>"]', re.MULTILINE)
    for sub in ("core/src", "libs/ai/worker"):
        base_dir = ctx.repo_root / sub
        if not base_dir.is_dir():
            continue
        for p in sorted(base_dir.rglob("*")):
            if not p.is_file() or p.suffix.lower() not in SOURCE_EXTENSIONS:
                continue
            rel = p.relative_to(ctx.repo_root).as_posix()
            if "/platform/" in rel:
                continue
            raw = p.read_text(encoding="utf-8-sig", errors="replace")
            cleaned = strip_cpp(raw, keep_strings=True, keep_raw_strings=False)
            for m in win_inc_re.finditer(cleaned):
                if not _is_inside_win32_cpp_block(cleaned, m.start()):
                    line = cleaned.count("\n", 0, m.start()) + 1
                    filtered_leaks.append(f"{rel}:{line}: forbidden unguarded #include <windows.h>")

    if filtered_leaks:
        return _fail(spec, t0, "; ".join(filtered_leaks))
    return _pass(spec, t0, "WIC and <windows.h> are gated to WIN32 in core and worker")


def check_f02_thirdparty_router(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    tp_main = ctx.repo_root / "cmake" / "JanusThirdParty.cmake"
    if not tp_main.is_file():
        return _fail(spec, t0, "Missing cmake/JanusThirdParty.cmake")
    txt = strip_cmake_comments(tp_main.read_text(encoding="utf-8"))
    missing: List[str] = []
    for expected in ("JANUS_THIRDPARTY_MODE", "LOCAL_WIN32", "SYSTEM_OR_VCPKG", "OHOS_PREBUILT"):
        if expected not in txt:
            missing.append(expected)
    for sub in ("JanusThirdPartyWin32.cmake", "JanusThirdPartyPosix.cmake", "JanusThirdPartyOhos.cmake"):
        if not (ctx.repo_root / "cmake" / sub).is_file():
            missing.append(f"cmake/{sub}")
    if not (ctx.repo_root / "vcpkg.json").is_file():
        missing.append("vcpkg.json")
    if re.search(r"3rdparty/opencv|\bTesseract\b|\bCNPY\b", txt):
        missing.append("legacy unused dependency reference in JanusThirdParty.cmake")
    if missing:
        return _fail(spec, t0, f"ThirdParty router incomplete: {', '.join(missing)}")
    return _pass(spec, t0, "JanusThirdParty multi-mode router and platform files present")


def check_f02_dll_breakpad_manifest(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    issues: List[str] = []
    core_cmake = ctx.repo_root / "core" / "CMakeLists.txt"
    base_cmake = ctx.repo_root / "base" / "CMakeLists.txt"
    manifest_path = ctx.repo_root / "licenses" / "multimedia" / "runtime-manifest.json"
    if not core_cmake.is_file() or not base_cmake.is_file() or not manifest_path.is_file():
        return _fail(spec, t0, "Missing core/CMakeLists.txt, base/CMakeLists.txt, or runtime-manifest.json")

    core_txt = strip_cmake_comments(core_cmake.read_text(encoding="utf-8"))
    for m in re.finditer(r"JANUS_[A-Z0-9_]+_RUNTIME_DLLS", core_txt):
        if not _is_inside_win32_cmake_block(core_txt, m.start()):
            issues.append(f"Unguarded {m.group(0)} in core/CMakeLists.txt")
            break

    base_txt = strip_cmake_comments(base_cmake.read_text(encoding="utf-8"))
    for m in re.finditer(r"\bbreakpad\b", base_txt, re.IGNORECASE):
        if not _is_inside_win32_cmake_block(base_txt, m.start()):
            issues.append("Breakpad not gated to WIN32 in base/CMakeLists.txt")
            break

    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    if "platforms" not in manifest and not any(k in manifest for k in ("darwin-arm64", "linux-x64")):
        issues.append("runtime-manifest.json lacks multi-platform nodes")

    if issues:
        return _fail(spec, t0, "; ".join(issues))
    return _pass(spec, t0, "Runtime DLL copies, Breakpad WIN32 gating, and multi-platform runtime-manifest verified")


def check_f03_archive_extractor(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    arch_cpp = ctx.repo_root / "core" / "src" / "ArchiveExtractor.cpp"
    if not arch_cpp.is_file():
        return _fail(spec, t0, "Missing core/src/ArchiveExtractor.cpp")
    txt = strip_cpp(arch_cpp.read_text(encoding="utf-8"), keep_strings=True, keep_raw_strings=False)
    for m in re.finditer(r"\barchive_read_open_filename_w\b", txt):
        if not _is_inside_win32_cpp_block(txt, m.start()):
            return _fail(spec, t0, "archive_read_open_filename_w used without _WIN32 guard")
    if "archive_read_open_filename(" not in txt or "encodeName" not in txt:
        return _fail(spec, t0, "POSIX ArchiveExtractor must use archive_read_open_filename + QFile::encodeName")
    if "GB18030" not in txt:
        return _fail(spec, t0, "ArchiveExtractor missing GB18030 CP936 decoder")
    return _pass(spec, t0, "ArchiveExtractor uses UTF-8/encodeName POSIX open and GB18030 decoder")


def check_f03_geometry_jpegtran(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    geom_cpp = ctx.repo_root / "plugins" / "geometry" / "src" / "GeometryPlugin.cpp"
    geom_cmake = ctx.repo_root / "plugins" / "geometry" / "CMakeLists.txt"
    if not geom_cpp.is_file():
        return _fail(spec, t0, "Missing plugins/geometry/src/GeometryPlugin.cpp")
    cpp_txt = strip_cpp(geom_cpp.read_text(encoding="utf-8"), keep_strings=True, keep_raw_strings=False)
    # Reject unconditional "jpegtran.exe" outside #ifdef _WIN32 / Q_OS_WIN
    for m in re.finditer(r'"jpegtran\.exe"', cpp_txt):
        if not _is_inside_win32_cpp_block(cpp_txt, m.start()):
            return _fail(spec, t0, 'Hardcoded "jpegtran.exe" without _WIN32 guard in GeometryPlugin.cpp')
    cmake_txt = strip_cmake_comments(geom_cmake.read_text(encoding="utf-8")) if geom_cmake.is_file() else ""
    if "tjTransform" not in cpp_txt and "turbojpeg" not in cmake_txt.lower() and '"jpegtran"' not in cpp_txt:
        return _fail(spec, t0, "GeometryPlugin missing cross-platform jpegtran lookup or turbojpeg tjTransform")
    return _pass(spec, t0, "Geometry plugin free of unconditional jpegtran.exe and supports cross-platform transform")


def check_f04_tests_decoupling(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    tests_cmake = ctx.repo_root / "tests" / "CMakeLists.txt"
    if not tests_cmake.is_file():
        return _fail(spec, t0, "Missing tests/CMakeLists.txt")
    txt = strip_cmake_comments(tests_cmake.read_text(encoding="utf-8"))
    missing: List[str] = []
    for tok in ("tUiKitSuite", "CoreEngine", "QtWidgetsHost", "Win32Only", "janus_configure_test_env"):
        if tok not in txt:
            missing.append(tok)
    if missing:
        return _fail(spec, t0, f"tests/CMakeLists.txt missing S03 decoupling items: {', '.join(missing)}")
    return _pass(spec, t0, "tests/CMakeLists.txt defines tUiKitSuite, labels, and janus_configure_test_env")


def check_f05_spi_purity(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    spi_dir = ctx.repo_root / "base" / "include" / "janus" / "spi"
    required = ("SpiTypes.h", "CorePlatformSpi.h", "InfraPlatformSpi.h")
    missing = [f for f in required if not (spi_dir / f).is_file()]
    if missing:
        return _fail(spec, t0, f"Missing SPI headers under base/include/janus/spi/: {missing}")
    leaks = scan_portability_leaks(
        ctx.repo_root,
        ["base/include/janus/spi"],
        [
            ("#include Qt header", r"#[ \t]*include[ \t]*[<\"](?:Q[A-Z]|Qt[A-Za-z0-9]*/)"),
            ("#include OS header", r"#[ \t]*include[ \t]*[<\"](?:windows\.h|wincodec\.h|unistd\.h|Cocoa/|AppKit/|X11/|wayland-)"),
        ],
        include_headers_only=True,
        exclude_platform_dirs=False,
    )
    if leaks:
        return _fail(spec, t0, "; ".join(leaks))
    return _pass(spec, t0, "SPI headers under base/include/janus/spi/ contain zero Qt and OS headers")


def check_f05_portability_base_core(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    patterns = (
        ("#ifdef Q_OS_WIN", r"#[ \t]*(?:ifdef|ifndef|if|elif)\b[^\n]*\bQ_OS_WIN\b"),
        ("#ifdef _WIN32", r"#[ \t]*(?:ifdef|ifndef|if|elif)\b[^\n]*\b_WIN32\b"),
        ("#include <windows.h>", r"#[ \t]*include[ \t]*[<\"](?:windows|wincodec|icm|dxgi|psapi|shobjidl[^>\"]*)\.h[>\"]"),
        ("Breakpad reference", r"\bBreakpad\b"),
    )
    hits = scan_portability_leaks(
        ctx.repo_root,
        ["base/include", "base/src", "core/include", "core/src"],
        patterns,
        include_headers_only=False,
        exclude_platform_dirs=True,
    )
    if hits:
        return _fail(spec, t0, f"Portability leaks ({len(hits)}): " + "; ".join(hits[:5]))
    return _pass(spec, t0, "0 Win32/Breakpad portability leaks in base/ and core/ public headers & non-platform sources")


def check_f05_future_result(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    fr_path = ctx.repo_root / "base" / "include" / "janus" / "base" / "FutureResult.h"
    if not fr_path.is_file():
        return _fail(spec, t0, "Missing base/include/janus/base/FutureResult.h")
    txt = strip_cpp(fr_path.read_text(encoding="utf-8"), keep_strings=True)
    private_hits: List[str] = []
    if re.search(r"\bQtPrivate\s*::", txt):
        private_hits.append("QtPrivate::")
    if re.search(r"\bResultIteratorBase\b", txt):
        private_hits.append("ResultIteratorBase")
    if re.search(r"#[ \t]*include[ \t]*[<\"](?:[^>\"]*/)?private/", txt):
        private_hits.append("#include <private/...>")
    if "qfutureinterface_p.h" in txt.lower():
        private_hits.append("qfutureinterface_p.h")
    if private_hits:
        return _fail(spec, t0, f"FutureResult.h uses private Qt API(s): {', '.join(private_hits)}")

    has_qfuture_take = ("takeResult" in txt or "onFailed" in txt)
    has_public_qfi_sync = (
        re.search(r"\bQFutureInterfaceBase\b", txt) is not None
        and re.search(r"\bmutex\s*\(", txt) is not None
        and re.search(r"\bresultStoreBase\s*\(", txt) is not None
    )
    if not has_qfuture_take and not has_public_qfi_sync:
        return _fail(
            spec,
            t0,
            "FutureResult.h does not use public Qt6 takeResult/onFailed or QFutureInterfaceBase::mutex()/resultStoreBase() API",
        )
    return _pass(spec, t0, "FutureResult.h uses public Qt6 QFuture/QFutureInterfaceBase API without private Qt APIs")


def check_f06_path_semantics(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    ps_h = ctx.repo_root / "base" / "include" / "janus" / "base" / "PathSemantics.h"
    if not ps_h.is_file():
        return _fail(spec, t0, "Missing base/include/janus/base/PathSemantics.h")
    hits = scan_portability_leaks(
        ctx.repo_root,
        ["core/src"],
        [
            ("hardcoded CaseInsensitive", r"\bQt::CaseInsensitive\b"),
            ("#ifdef Q_OS_WIN", r"#[ \t]*(?:ifdef|ifndef|if|elif)\b[^\n]*\bQ_OS_WIN\b"),
        ],
        exclude_platform_dirs=True,
    )
    # Limit Qt::CaseInsensitive path-folding check to path-managing files
    path_files = {"DirectoryNavigator.cpp", "RecentFiles.cpp", "EditRecord.cpp", "LibraryIndexStore.cpp"}
    filtered = [h for h in hits if Path(h.split(":")[0]).name in path_files or "Q_OS_WIN" in h]
    if filtered:
        return _fail(spec, t0, "; ".join(filtered[:5]))
    return _pass(spec, t0, "PathSemantics.h present and core/src path modules free of hardcoded CaseInsensitive/Q_OS_WIN")


def check_f06_posix_base_infra(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    linux_perf = ctx.repo_root / "base" / "src" / "platform" / "linux" / "PerfProcessSampler_linux.cpp"
    mac_perf = ctx.repo_root / "base" / "src" / "platform" / "macos" / "PerfProcessSampler_mac.mm"
    sig_guard = ctx.repo_root / "base" / "src" / "SingleInstanceGuard.cpp"
    missing: List[str] = []
    if not linux_perf.is_file():
        missing.append("PerfProcessSampler_linux.cpp")
    elif "/proc/" not in strip_cpp(linux_perf.read_text(encoding="utf-8", errors="replace"), keep_strings=True):
        missing.append("/proc/ reader in PerfProcessSampler_linux.cpp")
    if not mac_perf.is_file():
        missing.append("PerfProcessSampler_mac.mm")
    elif "proc_pid" not in strip_cpp(mac_perf.read_text(encoding="utf-8", errors="replace"), keep_strings=True):
        missing.append("proc_pidinfo/rusage in PerfProcessSampler_mac.mm")
    if not sig_guard.is_file() or "XDG_RUNTIME_DIR" not in strip_cpp(sig_guard.read_text(encoding="utf-8", errors="replace"), keep_strings=True):
        missing.append("XDG_RUNTIME_DIR in SingleInstanceGuard.cpp")
    if missing:
        return _fail(spec, t0, f"POSIX base infra gaps: {', '.join(missing)}")
    return _pass(spec, t0, "Linux /proc, macOS proc_pidinfo, and XDG_RUNTIME_DIR SingleInstanceGuard present")


def check_f07_core_qscreen_removal(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    hits = scan_portability_leaks(
        ctx.repo_root,
        ["core/include", "core/src"],
        [
            ("QScreen exposure", r"\bQScreen\b"),
            ("QGuiApplication exposure", r"\bQGuiApplication\b"),
            ("QWindowsScreen exposure", r"\bQWindowsScreen\b"),
        ],
        exclude_platform_dirs=True,
    )
    dc_h = ctx.repo_root / "core" / "include" / "janus" / "core" / "DisplayColor.h"
    if not dc_h.is_file() or "DisplayScreenDescriptor" not in dc_h.read_text(encoding="utf-8", errors="replace"):
        hits.append("DisplayScreenDescriptor missing in core/include/janus/core/DisplayColor.h")
    if hits:
        return _fail(spec, t0, "; ".join(hits[:5]))
    return _pass(spec, t0, "Zero QScreen/QGuiApplication/QWindowsScreen in core/ and DisplayScreenDescriptor present")


def check_f07_ui_shell_spis(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    spi = ctx.repo_root / "base" / "include" / "janus" / "spi" / "UiShellPlatformSpi.h"
    if not spi.is_file():
        return _fail(spec, t0, "Missing base/include/janus/spi/UiShellPlatformSpi.h")
    spi_txt = strip_cpp(spi.read_text(encoding="utf-8"), keep_strings=True)
    required_interfaces = (
        "ShellCapabilities",
        "IFileAssociationService",
        "IHostShellService",
        "IShareService",
        "IWallpaperService",
        "IWindowChromeBridge",
        "ITrayHostAdapter",
        "IScreenCaptureBackend",
        "IAppUpdateService",
        "IPrinterStatusService",
    )
    missing = [i for i in required_interfaces if i not in spi_txt]
    hits = scan_portability_leaks(
        ctx.repo_root,
        ["ui/src", "ui-kit/src"],
        [
            ("Win32 shell API", r"\b(?:DwmExtendFrameIntoClientArea|WM_NCHITTEST|EnumWindows)\b"),
            ("#include Win32 shell", r"#[ \t]*include[ \t]*[<\"](?:dwmapi|shlobj[^>\"]*|wintrust|winspool)\.h[>\"]"),
            ("winrt namespace", r"\bwinrt::"),
        ],
        exclude_platform_dirs=True,
    )
    if missing:
        hits.append("Missing UI shell SPIs: " + ", ".join(missing))
    if hits:
        return _fail(spec, t0, "; ".join(hits[:5]))
    return _pass(spec, t0, "UiShellPlatformSpi.h defines all shell SPIs and ui/ui-kit non-platform sources are Win32-free")


def check_f07_app_bootstrap(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    main_cpp = ctx.repo_root / "app" / "src" / "main.cpp"
    if not main_cpp.is_file():
        return _fail(spec, t0, "Missing app/src/main.cpp")
    txt = strip_cpp(main_cpp.read_text(encoding="utf-8"), keep_strings=False)
    txt_with_strings = strip_cpp(main_cpp.read_text(encoding="utf-8"), keep_strings=True)
    missing: List[str] = []
    if "AppPlatformBootstrap" not in txt:
        missing.append("AppPlatformBootstrap")
    if "FileOpen" not in txt and "QFileOpenEvent" not in txt:
        missing.append("QFileOpenEvent handler")
    if "pluginSearchDirectories" not in txt:
        missing.append("PlatformPaths::pluginSearchDirectories")
    if "fontengine=gdi" in txt_with_strings and "Q_OS_WIN" in txt_with_strings:
        missing.append("unextracted #ifdef Q_OS_WIN fontengine=gdi in main.cpp")
    if missing:
        return _fail(spec, t0, f"app/src/main.cpp gaps: {', '.join(missing)}")
    return _pass(spec, t0, "app/src/main.cpp uses AppPlatformBootstrap, QFileOpenEvent, and PlatformPaths")


def check_f08_core_facade(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    candidates = [
        ctx.repo_root / "core" / "include" / "janus" / "facade" / "CoreFacade.h",
        ctx.repo_root / "core-facade" / "include" / "janus" / "facade" / "CoreFacade.h",
    ]
    facade = next((p for p in candidates if p.is_file()), None)
    if facade is None:
        return _fail(spec, t0, "Missing CoreFacade.h under core/include/janus/facade/ or core-facade/")
    raw = facade.read_text(encoding="utf-8")
    no_strings = strip_cpp(raw, keep_strings=False)
    no_comments = strip_cpp(raw, keep_strings=True)
    issues: List[str] = []
    if re.search(r"#[ \t]*include[ \t]*[<\"](?:Q[A-Z]|Qt)", no_comments):
        issues.append("CoreFacade.h includes Qt header")
    for qt_type in ("QString", "QImage", "QWidget", "QObject", "QByteArray", "QColor"):
        if re.search(rf"\b{qt_type}\b", no_strings):
            issues.append(f"CoreFacade.h references {qt_type}")
    for sym in ("ITileSurfaceProvider", "DocumentStateSnapshot"):
        if sym not in no_strings:
            issues.append(f"CoreFacade.h missing {sym}")
    if issues:
        return _fail(spec, t0, "; ".join(issues))
    return _pass(spec, t0, "CoreFacade.h is pure C++20/POD without Qt types")


def check_f08_edit_operation_base(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    candidates = [
        ctx.repo_root / "plugin-sdk" / "include" / "janus" / "plugin" / "IEditOperationBase.h",
        ctx.repo_root / "plugin-sdk" / "include" / "janus" / "plugin" / "IEditOperation.h",
    ]
    target = next((p for p in candidates if p.is_file()), None)
    if target is None:
        return _fail(spec, t0, "Missing IEditOperationBase.h in plugin-sdk/include/janus/plugin/")
    raw = target.read_text(encoding="utf-8")
    no_strings = strip_cpp(raw, keep_strings=False)
    if re.search(r"\bQWidget\b", no_strings):
        return _fail(spec, t0, f"{target.name} exposes QWidget")
    no_comments = strip_cpp(raw, keep_strings=True)
    required_controls = ("slider", "toggle", "enum", "color", "cropRect", "point2d", "file")
    # Also inspect any parameter schema header/json in plugin-sdk if split
    sdk_text = no_comments
    for extra in (ctx.repo_root / "plugin-sdk").rglob("*"):
        if extra.is_file() and extra.suffix.lower() in (".h", ".hpp", ".json"):
            sdk_text += "\n" + extra.read_text(encoding="utf-8", errors="replace")
    missing = [c for c in required_controls if c not in sdk_text]
    if missing:
        return _fail(spec, t0, f"Plugin parameter schema missing control types: {missing}")
    return _pass(spec, t0, f"{target.name} has zero QWidget and schema defines all 7 control types")


def check_f08_pure_state_models(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    ok, errors = check_dependency_boundaries_tree(ctx.repo_root)
    if not ok:
        return _fail(spec, t0, "; ".join(errors[:5]))
    return _pass(spec, t0, "Dependency boundaries pass with 0 exceptions across decoupled pure state models")


def check_f09_shaders_and_rhi_cmakelists(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    ui_cmake = ctx.repo_root / "ui" / "CMakeLists.txt"
    vert = ctx.repo_root / "ui" / "resources" / "shaders" / "residency.vert"
    frag = ctx.repo_root / "ui" / "resources" / "shaders" / "residency.frag"
    if not ui_cmake.is_file() or not vert.is_file() or not frag.is_file():
        return _fail(spec, t0, "Missing ui/CMakeLists.txt or residency.{vert,frag} shaders")

    cmake_txt = strip_cmake_comments(ui_cmake.read_text(encoding="utf-8"))
    issues: List[str] = []
    for target in ("300 es", "330", "HLSL", "MSL", "SPIRV"):
        if target not in cmake_txt:
            issues.append(f"ui/CMakeLists.txt missing shader target '{target}'")

    for sh in (vert, frag):
        stxt = strip_cpp(sh.read_text(encoding="utf-8"), keep_strings=False)
        if "std140" not in stxt:
            issues.append(f"{sh.name} missing std140 UBO layout")

    hdr_leaks = scan_portability_leaks(
        ctx.repo_root,
        ["ui/include"],
        [("#include GuiPrivate/rhi", r"#[ \t]*include[ \t]*[<\"](?:QtGui/private/|private/qrhi|rhi/)")],
        include_headers_only=True,
        exclude_platform_dirs=False,
    )
    issues.extend(hdr_leaks)
    if issues:
        return _fail(spec, t0, "; ".join(issues))
    return _pass(spec, t0, "Multi-target qt_add_shaders, std140 UBO, and clean ui/include headers verified")


def check_f09_color_backends_and_gpu_probe(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    missing: List[str] = []
    dc_candidates = {
        "win": ("DisplayColor_win.cpp",),
        "macos": ("DisplayColor_mac.mm", "DisplayColor_mac.cpp"),
        "linux": ("DisplayColor_linux.cpp",),
        "harmony": ("DisplayColor_ohos.cpp", "DisplayColor_harmony.cpp"),
    }
    for folder, names in dc_candidates.items():
        if not any((ctx.repo_root / "core" / "src" / "platform" / folder / n).is_file() for n in names):
            missing.append(f"core/src/platform/{folder}/{names[0]}")

    gpu_probe = ctx.repo_root / "ui" / "src" / "GpuProbe.cpp"
    if not gpu_probe.is_file():
        missing.append("ui/src/GpuProbe.cpp")
    else:
        gtxt = strip_cpp(gpu_probe.read_text(encoding="utf-8", errors="replace"), keep_strings=True)
        for tok in ("llvmpipe", "lavapipe", "swiftshader", "VK_PHYSICAL_DEVICE_TYPE_CPU"):
            if tok.lower() not in gtxt.lower():
                missing.append(f"GpuProbe missing '{tok}' filter")

    rhi_widget = ctx.repo_root / "ui" / "src" / "RhiResidencyWidget.cpp"
    if not rhi_widget.is_file() or "RGBA8888" not in strip_cpp(rhi_widget.read_text(encoding="utf-8", errors="replace"), keep_strings=True):
        missing.append("RhiResidencyWidget RGBA8888 upload normalization")

    if missing:
        return _fail(spec, t0, f"S06 gaps: {', '.join(missing)}")
    return _pass(spec, t0, "4-OS DisplayColor backends, GpuProbe software filter, and RGBA8888 upload verified")


def validate_model_assets_json(path: Path) -> Tuple[bool, str]:
    if not path.is_file():
        return False, f"Missing {path}"
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except json.JSONDecodeError as exc:
        return False, f"Invalid JSON in model-assets.json: {exc}"
    if data.get("schemaVersion") != 2:
        return False, f"Expected schemaVersion == 2, got {data.get('schemaVersion')}"
    required_triplets = ("windows-x64", "darwin-arm64", "darwin-x64", "linux-x64", "linux-arm64", "harmony-arm64")
    for section in ("runtimes", "gpuRuntimes"):
        sec_obj = data.get(section)
        if not isinstance(sec_obj, dict):
            return False, f"Missing '{section}' mapping in model-assets.json"
        for triplet in required_triplets:
            if triplet not in sec_obj:
                return False, f"Missing triplet '{triplet}' in {section}"
    models = data.get("models")
    if not isinstance(models, list) or len(models) < 4:
        return False, "model-assets.json missing complete models list"
    return True, "model-assets.json v2 covers all 6 platform triplets"


def check_f10_model_assets_v2(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    ok, msg = validate_model_assets_json(ctx.repo_root / "libs" / "ai" / "model-assets.json")
    return _pass(spec, t0, msg) if ok else _fail(spec, t0, msg)


def check_f10_worker_portability(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    hits = scan_portability_leaks(
        ctx.repo_root,
        ["libs/ai/src"],
        [
            ("Win32 API", r"\b(?:CreateDXGIFactory1|CreateJobObjectW)\b"),
            ("#include <windows.h>", r"#[ \t]*include[ \t]*<windows\.h>"),
        ],
        exclude_platform_dirs=True,
    )
    ms_cpp = ctx.repo_root / "libs" / "ai" / "src" / "ModelStore.cpp"
    wp_cpp = ctx.repo_root / "libs" / "ai" / "src" / "WorkerProcess.cpp"
    combined = ""
    for p in (ms_cpp, wp_cpp):
        if p.is_file():
            combined += p.read_text(encoding="utf-8", errors="replace")
    if "JANUS_AI_WORKER_PATH" not in combined:
        hits.append("JANUS_AI_WORKER_PATH env override missing in libs/ai/src/")
    if hits:
        return _fail(spec, t0, "; ".join(hits[:5]))
    return _pass(spec, t0, "libs/ai/src free of unguarded Win32/DXGI/JobObject coupling and honors JANUS_AI_WORKER_PATH")


def check_f11_plugin_sdk_market_static(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    helpers = ctx.repo_root / "cmake" / "JanusHelpers.cmake"
    market_py = ctx.repo_root / "scripts" / "make-plugin-market.py"
    mkt_sig = ctx.repo_root / "plugin-sdk" / "src" / "MarketSignature.cpp"
    pm_cpp = ctx.repo_root / "plugin-sdk" / "src" / "PluginManager.cpp"
    plg_cmake = ctx.repo_root / "plugins" / "CMakeLists.txt"

    issues: List[str] = []
    if not helpers.is_file() or ".dylib" not in strip_cmake_comments(helpers.read_text(encoding="utf-8", errors="replace")):
        issues.append('cmake/JanusHelpers.cmake missing APPLE SUFFIX ".dylib"')
    if not market_py.is_file():
        issues.append("Missing scripts/make-plugin-market.py")
    if not mkt_sig.is_file() or "CMS_verify" not in strip_cpp(mkt_sig.read_text(encoding="utf-8", errors="replace"), keep_strings=True):
        issues.append("MarketSignature.cpp missing OpenSSL CMS_verify")
    if not pm_cpp.is_file() or "JANUS_HOST_PLATFORM" not in strip_cpp(pm_cpp.read_text(encoding="utf-8", errors="replace"), keep_strings=True):
        issues.append("PluginManager.cpp missing JANUS_HOST_PLATFORM")
    if not plg_cmake.is_file():
        issues.append("Missing plugins/CMakeLists.txt")
    else:
        ptxt = strip_cmake_comments(plg_cmake.read_text(encoding="utf-8", errors="replace"))
        for opt in ("JANUS_ENABLE_GPL_PLUGINS", "JANUS_PLUGINS_HEADLESS"):
            if opt not in ptxt:
                issues.append(f"plugins/CMakeLists.txt missing {opt}")
    if issues:
        return _fail(spec, t0, "; ".join(issues))
    return _pass(spec, t0, "Plugin SDK .dylib suffix, CMS_verify, make-plugin-market.py, and CMake toggles verified")


def check_f11_ocr_cross_platform_static(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    ocr_cmake = ctx.repo_root / "plugins" / "ocr" / "CMakeLists.txt"
    if not ocr_cmake.is_file():
        return _fail(spec, t0, "Missing plugins/ocr/CMakeLists.txt")
    txt = strip_cmake_comments(ocr_cmake.read_text(encoding="utf-8"))
    if re.search(r"if\s*\(\s*NOT\s+WIN32\s*\)\s*return\s*\(\s*\)", txt, re.IGNORECASE):
        return _fail(spec, t0, "plugins/ocr/CMakeLists.txt still has unconditional if(NOT WIN32) return()")
    for m in re.finditer(r"\bwindowsapp\b", txt):
        if not _is_inside_win32_cmake_block(txt, m.start()):
            return _fail(spec, t0, "plugins/ocr/CMakeLists.txt links windowsapp without WIN32 guard")
    return _pass(spec, t0, "plugins/ocr/CMakeLists.txt enables cross-platform OCR backends")


def validate_macos_resources(repo_root: Path) -> Tuple[bool, List[str]]:
    issues: List[str] = []
    info_plist = repo_root / "app" / "resources" / "Info.plist.in"
    entitlements = repo_root / "app" / "resources" / "entitlements.plist"
    icns = repo_root / "app" / "resources" / "JanusPic.icns"

    for name, p in (("Info.plist.in", info_plist), ("entitlements.plist", entitlements)):
        if not p.is_file():
            issues.append(f"Missing app/resources/{name}")
            continue
        try:
            ET.fromstring(p.read_text(encoding="utf-8"))
        except ET.ParseError as exc:
            issues.append(f"Invalid XML in {name}: {exc}")

    if info_plist.is_file():
        itxt = info_plist.read_text(encoding="utf-8", errors="replace")
        for key in ("CFBundleDocumentTypes", "NSScreenCaptureUsageDescription", "NSAppleEventsUsageDescription"):
            if key not in itxt:
                issues.append(f"Info.plist.in missing key: {key}")
        # Count UTI/extension entries
        if len(re.findall(r"<string>[^<]+</string>", itxt)) < 15:
            issues.append("Info.plist.in declares fewer than 15 document types/UTIs")

    if not icns.is_file():
        issues.append("Missing app/resources/JanusPic.icns")
    else:
        hdr = icns.read_bytes()[:4]
        if hdr != b"icns":
            issues.append(f"JanusPic.icns invalid magic bytes: {hdr!r}")

    return len(issues) == 0, issues


def check_f12_macos_resources(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    ok, issues = validate_macos_resources(ctx.repo_root)
    return _pass(spec, t0, "Info.plist.in, entitlements.plist, and JanusPic.icns valid") if ok else _fail(spec, t0, "; ".join(issues))


def check_f12_macos_platform_sources(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    expected = (
        "ui/src/platform/macos/MacWindowChrome.mm",
        "ui-kit/src/platform/macos/ScreenshotCapture_mac.mm",
        "base/src/platform/macos/AutostartManager_mac.mm",
        "base/src/platform/macos/GlobalHotkeyManager_mac.mm",
        "core/src/platform/macos/SystemThumbnailer_mac.mm",
        "core/src/platform/macos/VideoThumbnailer_mac.mm",
        "core/src/platform/macos/DisplayColor_mac.mm",
    )
    missing = [rel for rel in expected if not (ctx.repo_root / rel).is_file()]
    if missing:
        return _fail(spec, t0, f"Missing macOS platform files: {missing}")
    return _pass(spec, t0, "All required macOS Cocoa/AppKit platform backend files present")


def validate_linux_desktop_and_mime(repo_root: Path) -> Tuple[bool, List[str]]:
    issues: List[str] = []
    desktop = repo_root / "app" / "resources" / "com.janus.JanusPic.desktop.in"
    mime = repo_root / "app" / "resources" / "januspic-mime.xml"
    if not desktop.is_file():
        issues.append("Missing app/resources/com.janus.JanusPic.desktop.in")
    else:
        dtxt = desktop.read_text(encoding="utf-8", errors="replace")
        for req in ("[Desktop Entry]", "Exec=", "MimeType=", "image/jxl", "image/avif", "image/heic", "image/x-exr"):
            if req not in dtxt:
                issues.append(f"Desktop entry missing '{req}'")
    if not mime.is_file():
        issues.append("Missing app/resources/januspic-mime.xml")
    else:
        try:
            root = ET.fromstring(mime.read_text(encoding="utf-8"))
            if "mime-info" not in root.tag:
                issues.append("januspic-mime.xml root element is not <mime-info>")
        except ET.ParseError as exc:
            issues.append(f"Invalid XML in januspic-mime.xml: {exc}")
    return len(issues) == 0, issues


def check_f13_linux_desktop_mime(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    ok, issues = validate_linux_desktop_and_mime(ctx.repo_root)
    return _pass(spec, t0, "FreeDesktop .desktop.in and januspic-mime.xml valid") if ok else _fail(spec, t0, "; ".join(issues))


def check_f13_linux_platform_sources(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    expected = (
        "ui/src/platform/linux/FileAssociation_linux.cpp",
        "ui/src/platform/linux/WallpaperService_linux.cpp",
        "ui/src/platform/linux/HostShellService_linux.cpp",
        "ui/src/platform/linux/PrinterStatusService_linux.cpp",
        "ui-kit/src/platform/linux/ScreenshotCapture_linux.cpp",
        "base/src/platform/linux/AutostartManager_linux.cpp",
        "base/src/platform/linux/GlobalHotkeyManager_linux.cpp",
        "core/src/platform/linux/SystemThumbnailer_linux.cpp",
        "core/src/platform/linux/VideoThumbnailer_linux.cpp",
    )
    missing = [rel for rel in expected if not (ctx.repo_root / rel).is_file()]
    if missing:
        return _fail(spec, t0, f"Missing Linux platform files: {missing}")
    return _pass(spec, t0, "All required Linux X11/Wayland/DBus platform backend files present")


# ---------------------------------------------------------------------------
# HarmonyOS Static Checks (F14 - always harmony_device_verified = false)
# ---------------------------------------------------------------------------


def check_f14_ohos_toolchain_headless(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    tc = ctx.repo_root / "cmake" / "toolchains" / "ohos.cmake"
    root_cmake = ctx.repo_root / "CMakeLists.txt"
    if not tc.is_file():
        return _fail(spec, t0, "Missing cmake/toolchains/ohos.cmake", harmony_device_verified=False)
    tc_txt = tc.read_text(encoding="utf-8", errors="replace")
    if "aarch64-linux-ohos" not in tc_txt and "x86_64-linux-ohos" not in tc_txt:
        return _fail(spec, t0, "ohos.cmake missing OHOS target triple", harmony_device_verified=False)
    cm_txt = root_cmake.read_text(encoding="utf-8", errors="replace") if root_cmake.is_file() else ""
    if "JANUS_HEADLESS_CORE_ONLY" not in cm_txt or "JANUS_PLUGINS_HEADLESS" not in cm_txt:
        return _fail(spec, t0, "CMakeLists.txt missing JANUS_HEADLESS_CORE_ONLY / JANUS_PLUGINS_HEADLESS", harmony_device_verified=False)
    return _pass(spec, t0, "ohos.cmake toolchain and headless CMake options present (static-only)", harmony_device_verified=False)


def validate_harmony_json5_tree(repo_root: Path) -> Tuple[bool, List[str]]:
    issues: List[str] = []
    for rel in (
        "harmony/AppScope/app.json5",
        "harmony/entry/src/main/module.json5",
        "harmony/entry/oh-package.json5",
    ):
        p = repo_root / rel
        if not p.is_file():
            issues.append(f"Missing {rel}")
            continue
        try:
            parsed = parse_json5(p.read_text(encoding="utf-8"))
        except Exception as exc:
            issues.append(f"Invalid JSON5 in {rel}: {exc}")
            continue
        if not isinstance(parsed, dict):
            issues.append(f"Expected JSON5 object in {rel}, got {type(parsed).__name__}")
            continue
        if rel.endswith("module.json5"):
            mod = parsed.get("module")
            if not isinstance(mod, dict):
                issues.append("module.json5 missing 'module' object")
                continue
            abilities = mod.get("abilities")
            if not isinstance(abilities, list):
                issues.append("module.json5 missing 'abilities' array")
                continue
            names = {a.get("name") for a in abilities if isinstance(a, dict)}
            for req_ab in ("MainAbility", "BrowserAbility", "DualPageAbility"):
                if req_ab not in names:
                    issues.append(f"module.json5 missing ability {req_ab}")
            skills_text = json.dumps(abilities)
            if "ohos.want.action.viewData" not in skills_text:
                issues.append("module.json5 missing ohos.want.action.viewData skill")
            uris = []
            for ab in abilities:
                if not isinstance(ab, dict):
                    continue
                skills = ab.get("skills", [])
                if not isinstance(skills, list):
                    continue
                for sk in skills:
                    if isinstance(sk, dict) and isinstance(sk.get("uris"), list):
                        uris.extend(sk.get("uris", []))
            if len(uris) < 15:
                issues.append(f"module.json5 declares only {len(uris)} skill URIs (<15)")
            if not mod.get("requestPermissions"):
                issues.append("module.json5 missing requestPermissions")
    if not (repo_root / "harmony" / "entry" / "hvigorfile.ts").is_file():
        issues.append("Missing harmony/entry/hvigorfile.ts")
    return len(issues) == 0, issues


def check_f14_harmony_json5(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    ok, issues = validate_harmony_json5_tree(ctx.repo_root)
    if not ok:
        return _fail(spec, t0, "; ".join(issues), harmony_device_verified=False)
    return _pass(spec, t0, "HarmonyOS Stage JSON5 manifests and abilities/skills valid (static-only)", harmony_device_verified=False)


def check_f14_harmony_napi_cpp(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    cpp_dir = ctx.repo_root / "harmony" / "entry" / "src" / "main" / "cpp"
    if not cpp_dir.is_dir():
        return _fail(spec, t0, "Missing harmony/entry/src/main/cpp/", harmony_device_verified=False)
    required = (
        "CMakeLists.txt",
        "JanusNapiModule.cpp",
        "NapiCoreHost.cpp",
        "NapiCanvasRenderer.cpp",
        "NapiPluginBridge.cpp",
        "NapiAiBridge.cpp",
    )
    missing = [f for f in required if not (cpp_dir / f).is_file()]
    if missing:
        return _fail(spec, t0, f"Missing HarmonyOS N-API files: {missing}", harmony_device_verified=False)

    stripped_parts: List[str] = []
    for p in sorted(cpp_dir.rglob("*")):
        if not p.is_file():
            continue
        raw_p = p.read_text(encoding="utf-8", errors="replace")
        if p.name == "CMakeLists.txt" or p.suffix.lower() == ".cmake":
            stripped_parts.append(strip_cmake_comments(raw_p))
        else:
            stripped_parts.append(strip_cpp(raw_p, keep_strings=True))
    combined = "\n".join(stripped_parts)
    issues: List[str] = []
    for sym in ("janus_napi", "napi_threadsafe_function", "OH_NativeWindow", "OH_LOG_Print"):
        if sym not in combined:
            issues.append(f"N-API bridge missing {sym}")
    for forbidden in ("Qt6::Widgets", "QWidget", "libX11", "X11", "Wayland", "dlopen"):
        if re.search(rf"\b{re.escape(forbidden)}\b", combined):
            issues.append(f"Forbidden reference '{forbidden}' in harmony C++/CMake")
    if issues:
        return _fail(spec, t0, "; ".join(issues), harmony_device_verified=False)
    return _pass(spec, t0, "HarmonyOS N-API bridge exports janus_napi with OH_NativeWindow & zero QtWidgets/X11", harmony_device_verified=False)


def check_f14_harmony_arkts_ui(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    ets_dir = ctx.repo_root / "harmony" / "entry" / "src" / "main" / "ets"
    if not ets_dir.is_dir():
        return _fail(spec, t0, "Missing harmony/entry/src/main/ets/", harmony_device_verified=False)
    required_pages = ("MainViewerPage.ets", "BrowserPage.ets", "DualPage.ets", "ComparePage.ets", "SettingsPage.ets")
    found_files = {p.name: p for p in ets_dir.rglob("*.ets") if p.is_file()}
    missing = [p for p in (*required_pages, "PluginParamSheet.ets") if p not in found_files]
    if missing:
        return _fail(spec, t0, f"Missing ArkTS files: {missing}", harmony_device_verified=False)

    all_ets = "\n".join(p.read_text(encoding="utf-8", errors="replace") for p in found_files.values())
    issues: List[str] = []
    if "<XComponent" not in all_ets or "janus_napi" not in all_ets:
        issues.append("ArkTS pages missing <XComponent libraryname=\"janus_napi\">")
    if "accessibilityText" not in all_ets:
        issues.append("ArkTS UI missing accessibilityText attributes")
    sheet_txt = found_files["PluginParamSheet.ets"].read_text(encoding="utf-8", errors="replace")
    if "accessibilityText" not in sheet_txt:
        issues.append("PluginParamSheet.ets missing accessibilityText")
    if "PluginDialogHost" in all_ets or "QWidget" in all_ets:
        issues.append("ArkTS UI leaks QWidget/PluginDialogHost")
    if issues:
        return _fail(spec, t0, "; ".join(issues), harmony_device_verified=False)
    return _pass(spec, t0, "HarmonyOS ArkTS Stage pages and PluginParamSheet verified (static-only)", harmony_device_verified=False)


def extract_cpp_theme_tokens(repo_root: Path) -> Tuple[Dict[str, str], Dict[str, str]]:
    """Extract hex colors for ThemeToken enum names from ThemeTypes.h + ThemeTokens.cpp."""
    types_h = repo_root / "plugin-sdk" / "include" / "janus" / "plugin" / "ThemeTypes.h"
    tokens_cpp = repo_root / "ui-kit" / "src" / "ThemeTokens.cpp"
    if not types_h.is_file() or not tokens_cpp.is_file():
        return {}, {}

    htxt = strip_cpp(types_h.read_text(encoding="utf-8"), keep_strings=False)
    m_enum = re.search(r"enum\s+class\s+ThemeToken\s*\{(.*?)\}", htxt, re.DOTALL)
    if not m_enum:
        return {}, {}
    names = [tok.strip().split("=")[0].strip() for tok in m_enum.group(1).split(",") if tok.strip()]
    names = [n for n in names if n and n != "Count"]

    ctxt = strip_cpp(tokens_cpp.read_text(encoding="utf-8"), keep_strings=False)

    def parse_array(arr_name: str) -> Dict[str, str]:
        m = re.search(rf"{arr_name}\b[^{{]*\{{(.*?)\}};", ctxt, re.DOTALL)
        if not m:
            return {}
        hexes = re.findall(r"\{0x([0-9A-Fa-f]{6})\s*,", m.group(1))
        return {name: f"#{h.upper()}" for name, h in zip(names, hexes)}

    return parse_array("kLight"), parse_array("kDark")


def check_f14_theme_tokens_sync(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    candidates = list((ctx.repo_root / "harmony").rglob("theme-tokens.json")) if (ctx.repo_root / "harmony").is_dir() else []
    if not candidates:
        return _fail(spec, t0, "Missing theme-tokens.json under harmony/", harmony_device_verified=False)
    tokens_json = json.loads(candidates[0].read_text(encoding="utf-8"))
    cpp_light, cpp_dark = extract_cpp_theme_tokens(ctx.repo_root)
    if not cpp_light or not cpp_dark:
        return _fail(spec, t0, "Unable to extract kLight/kDark tokens from ThemeTokens.cpp", harmony_device_verified=False)

    mismatches: List[str] = []
    for mode_key, cpp_map in (("light", cpp_light), ("dark", cpp_dark)):
        jmap = tokens_json.get(mode_key)
        if not isinstance(jmap, dict) or not jmap:
            mismatches.append(f"theme-tokens.json missing '{mode_key}' object")
            continue
        for k, v in jmap.items():
            if k in cpp_map and isinstance(v, str) and v.upper() != cpp_map[k]:
                mismatches.append(f"{mode_key}.{k}={v} != C++ {cpp_map[k]}")
    if mismatches:
        return _fail(spec, t0, "; ".join(mismatches[:5]), harmony_device_verified=False)
    return _pass(spec, t0, "theme-tokens.json light/dark colors match ThemeTokens.cpp (harmony_device_verified=false)", harmony_device_verified=False)


def check_f15_ci_workflows_and_manifest(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    wf_dir = ctx.repo_root / ".github" / "workflows"
    issues: List[str] = []
    for wf in ("ci.yml", "nightly.yml", "release.yml"):
        p = wf_dir / wf
        if not p.is_file():
            issues.append(f"Missing .github/workflows/{wf}")
            continue
        ok, errs, parsed = validate_yaml_workflow(p.read_text(encoding="utf-8"))
        if not ok:
            issues.extend([f"{wf}: {e}" for e in errs])
            continue
        jobs = parsed["jobs"]
        raw_txt = p.read_text(encoding="utf-8", errors="replace")
        if wf == "ci.yml":
            for req in ("dependency-boundaries", "windows", "macos", "linux", "harmonyos"):
                if req not in jobs:
                    issues.append(f"ci.yml missing job '{req}'")
            if "verify-translations" not in raw_txt:
                issues.append("ci.yml missing verify-translations check")
        elif wf == "nightly.yml":
            if "50" not in raw_txt:
                issues.append("nightly.yml missing >=50% coverage threshold")
        elif wf == "release.yml":
            for req in ("windows-release", "macos-release", "linux-release", "harmony-release", "publish-release"):
                if req not in jobs:
                    issues.append(f"release.yml missing job '{req}'")

    manifest = ctx.repo_root / "licenses" / "multimedia" / "runtime-manifest.json"
    if not manifest.is_file():
        issues.append("Missing licenses/multimedia/runtime-manifest.json")
    else:
        try:
            json.loads(manifest.read_text(encoding="utf-8"))
        except json.JSONDecodeError as exc:
            issues.append(f"Invalid runtime-manifest.json: {exc}")

    if issues:
        return _fail(spec, t0, "; ".join(issues[:6]))
    return _pass(spec, t0, "CI/Nightly/Release YAML workflows and runtime-manifest.json validated")


def check_f15_packaging_shell_scripts(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    scripts = (
        "packaging/macos/build-dmg.sh",
        "packaging/linux/build-deb.sh",
        "packaging/linux/build-appimage.sh",
        "packaging/harmony/build-hap.sh",
        "scripts/ci-macos.sh",
        "scripts/ci-linux.sh",
        "scripts/ci-ohos.sh",
    )
    issues: List[str] = []
    for rel in scripts:
        p = ctx.repo_root / rel
        if not p.is_file():
            issues.append(f"Missing {rel}")
            continue
        txt = p.read_text(encoding="utf-8", errors="replace")
        if not txt.strip():
            issues.append(f"Empty script {rel}")
            continue
        if not txt.startswith("#!/"):
            issues.append(f"Missing shebang in {rel}")
        # Run bash -n when bash is available on POSIX (avoid Git Bash path translation pitfalls on Windows unless present)
        if not sys.platform.startswith("win"):
            proc = subprocess.run(["bash", "-n", str(p)], capture_output=True, text=True, timeout=15)
            if proc.returncode != 0:
                issues.append(f"bash -n failed for {rel}: {proc.stderr.strip()}")
    if issues:
        return _fail(spec, t0, "; ".join(issues))
    return _pass(spec, t0, "All 7 cross-platform packaging and CI shell scripts present and syntactically valid")


# ---------------------------------------------------------------------------
# Tier 2 Static Defect-Injection & Boundary Checks
# ---------------------------------------------------------------------------


def _run_mutated_static_oracle(
    spec: TestCaseSpec,
    variant: str,
    checker_fn: Any,
    expected_substr: str = "",
) -> CaseResult:
    t0 = time.monotonic()
    with tempfile.TemporaryDirectory(prefix="janus-e2e-mut-") as td:
        tmp_root = Path(td)
        fixtures.create_synthetic_repo(tmp_root, variant=variant)
        mut_ctx = RunContext(
            repo_root=tmp_root,
            build_dir=None,
            target_env="repo-static",
            host_env="repo-static",
            strict=True,
            temp_root=tmp_root,
        )
        res = checker_fn(mut_ctx, spec)
        if res.status != TestStatus.FAIL:
            return _fail(spec, t0, f"Defect injection '{variant}' unexpectedly passed instead of failing")
        if expected_substr and expected_substr.lower() not in res.message.lower():
            return _fail(spec, t0, f"Defect '{variant}' failed with unexpected message: {res.message}")
        return _pass(spec, t0, f"Confirmed static oracle rejects '{variant}': {res.message}")


def check_t2_presets_regression(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    res1 = _run_mutated_static_oracle(spec, "missing_preset", check_f01_presets, "ci-vs-x64")
    if res1.status != TestStatus.PASS:
        return res1
    return _run_mutated_static_oracle(spec, "missing_preset_condition", check_f01_presets, "condition")


def check_t2_unguarded_win32_cmake(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    with tempfile.TemporaryDirectory(prefix="janus-e2e-mut-") as td:
        tmp_root = fixtures.create_synthetic_repo(Path(td), variant="unguarded_win32_cmake")
        mut_ctx = RunContext(tmp_root, None, "repo-static", "repo-static", True, tmp_root)
        r = check_f01_wic_win32_gating(mut_ctx, spec)
        if r.status != TestStatus.FAIL:
            return _fail(spec, t0, "Unguarded windowscodecs in root/core CMake was not rejected")
        return _pass(spec, t0, f"Unguarded Win32 CMake rejected: {r.message}")


def check_t2_legacy_3rdparty_leak(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    return _run_mutated_static_oracle(spec, "legacy_3rdparty_cmake", check_f02_thirdparty_router, "legacy")


def check_t2_unguarded_dll_copy(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    return _run_mutated_static_oracle(spec, "unguarded_dll_copy", check_f02_dll_breakpad_manifest, "unguarded")


def check_t2_archive_wide_path_unguarded(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    return _run_mutated_static_oracle(spec, "archive_wide_path_unguarded", check_f03_archive_extractor, "_WIN32")


def check_t2_boundary_forbidden_include(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    with tempfile.TemporaryDirectory(prefix="janus-e2e-mut-") as td:
        tmp_root = fixtures.create_synthetic_repo(Path(td), variant="forbidden_base_ui_include")
        ok, errs = check_dependency_boundaries_tree(tmp_root)
        if ok or not any("forbidden include" in e for e in errs):
            return _fail(spec, t0, f"Expected forbidden include error, got ok={ok}, errs={errs}")
        return _pass(spec, t0, f"BoundaryChecker rejected forbidden include: {errs[0]}")


def check_t2_boundary_shell_qt(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    with tempfile.TemporaryDirectory(prefix="janus-e2e-mut-") as td:
        tmp_root = fixtures.create_synthetic_repo(Path(td), variant="qt_in_shell")
        ok, errs = check_dependency_boundaries_tree(tmp_root)
        if ok or not any("Shell must not include Qt" in e for e in errs):
            return _fail(spec, t0, f"Expected Shell Qt rejection, got ok={ok}, errs={errs}")
        return _pass(spec, t0, f"BoundaryChecker rejected Qt in shell: {errs[0]}")


def check_t2_translation_cjk_qstringliteral(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    with tempfile.TemporaryDirectory(prefix="janus-e2e-mut-") as td:
        tmp_root = fixtures.create_synthetic_repo(Path(td), variant="cjk_qstring_literal")
        ok, errs = validate_translations_tree(tmp_root)
        if ok or not any("QStringLiteral" in e for e in errs):
            return _fail(spec, t0, f"Expected CJK QStringLiteral failure, got ok={ok}, errs={errs}")
        return _pass(spec, t0, f"Translation validator rejected CJK QStringLiteral: {errs[0]}")


def check_t2_translation_ts_cjk_mismatch(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    with tempfile.TemporaryDirectory(prefix="janus-e2e-mut-") as td:
        tmp_root = fixtures.create_synthetic_repo(Path(td), variant="cjk_in_en_ts")
        ok, errs = validate_translations_tree(tmp_root)
        joined = "\n".join(errs)
        if ok or ("Chinese text remains" not in joined and "Qt placeholders differ" not in joined):
            return _fail(spec, t0, f"Expected TS CJK/placeholder rejection, got ok={ok}, errs={errs}")
        return _pass(spec, t0, f"Translation validator rejected CJK/placeholder defect: {errs[0]}")


def _iter_cmake_call_bodies(txt: str, command_name: str) -> List[str]:
    """Extract argument bodies of all ``command_name(...)`` calls using balanced parentheses."""
    bodies: List[str] = []
    pat = re.compile(rf"(?<![A-Za-z0-9_]){re.escape(command_name)}\s*\(", re.IGNORECASE)
    pos = 0
    n = len(txt)
    while pos < n:
        m = pat.search(txt, pos)
        if not m:
            break
        start = m.end()
        depth = 1
        i = start
        in_quote = False
        while i < n and depth > 0:
            ch = txt[i]
            if in_quote:
                if ch == "\\" and i + 1 < n:
                    i += 2
                    continue
                if ch == '"':
                    in_quote = False
            else:
                if ch == '"':
                    in_quote = True
                elif ch == "(":
                    depth += 1
                elif ch == ")":
                    depth -= 1
                    if depth == 0:
                        bodies.append(txt[start:i])
                        break
            i += 1
        pos = i + 1
    return bodies


def check_t2_odr_hybrid_targets(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    tests_cmake = ctx.repo_root / "tests" / "CMakeLists.txt"
    if not tests_cmake.is_file():
        return _fail(spec, t0, "Missing tests/CMakeLists.txt")
    txt = strip_cmake_comments(tests_cmake.read_text(encoding="utf-8"))
    # Collect all target_link_libraries(<target> ...) and target_sources(<target> ...) calls.
    links_by_target: Dict[str, str] = {}
    for body in _iter_cmake_call_bodies(txt, "target_link_libraries"):
        parts = body.split(None, 1)
        if parts:
            tname = parts[0]
            rest = parts[1] if len(parts) > 1 else ""
            links_by_target[tname] = links_by_target.get(tname, "") + "\n" + rest

    extra_srcs_by_target: Dict[str, str] = {}
    for body in _iter_cmake_call_bodies(txt, "target_sources"):
        parts = body.split(None, 1)
        if parts:
            tname = parts[0]
            rest = parts[1] if len(parts) > 1 else ""
            extra_srcs_by_target[tname] = extra_srcs_by_target.get(tname, "") + "\n" + rest

    # Detect targets that both direct-compile core/src/*.cpp (or ui/src/*.cpp) AND link janus-core (or janus-ui)
    # without ODR-safe decoupling.
    conflicts: List[str] = []
    for body in _iter_cmake_call_bodies(txt, "add_executable"):
        parts = body.split(None, 1)
        if not parts:
            continue
        tname = parts[0]
        srcs = (parts[1] if len(parts) > 1 else "") + "\n" + extra_srcs_by_target.get(tname, "")
        linked = links_by_target.get(tname, "")

        has_core_src = bool(re.search(r"(?<![A-Za-z0-9_-])core/src/[A-Za-z0-9_./-]+\.c(?:pp|xx|c)?\b", srcs))
        links_core = bool(re.search(r"(?<![A-Za-z0-9_-])(?:janus::core|janus-core)(?![A-Za-z0-9_-])", linked))
        if has_core_src and links_core:
            conflicts.append(f"{tname} both direct-compiles core/src/*.cpp and links janus-core")

        has_ui_src = bool(re.search(r"(?<![A-Za-z0-9_-])ui/src/[A-Za-z0-9_./-]+\.c(?:pp|xx|c)?\b", srcs))
        links_ui = bool(re.search(r"(?<![A-Za-z0-9_-])(?:janus::ui|janus-ui)(?![A-Za-z0-9_-])", linked))
        if has_ui_src and links_ui:
            conflicts.append(f"{tname} both direct-compiles ui/src/*.cpp and links janus-ui")
    if conflicts:
        return _fail(spec, t0, "; ".join(conflicts))
    return _pass(spec, t0, "Zero Category III dual-link + direct-compile ODR conflicts in tests/CMakeLists.txt")


def check_t2_non_platform_win32_rejected(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    # First confirm clean synthetic repo (including CleanComments.cpp) passes!
    with tempfile.TemporaryDirectory(prefix="janus-e2e-clean-") as td_clean:
        clean_root = fixtures.create_synthetic_repo(Path(td_clean), variant="valid")
        clean_ctx = RunContext(clean_root, None, "repo-static", "repo-static", True, clean_root)
        if check_f05_portability_base_core(clean_ctx, spec).status != TestStatus.PASS:
            return _fail(spec, t0, "False positive triggered on comment-only CleanComments.cpp")
    return _run_mutated_static_oracle(spec, "win32_in_base", check_f05_portability_base_core, "Q_OS_WIN")


def check_t2_spi_qt_leak_rejected(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    return _run_mutated_static_oracle(spec, "spi_qt_leak", check_f05_spi_purity, "Qt header")


def check_t2_qscreen_leak_rejected(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    return _run_mutated_static_oracle(spec, "qscreen_in_core_hdr", check_f07_core_qscreen_removal, "QScreen")


def check_t2_dwmapi_in_ui_rejected(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    return _run_mutated_static_oracle(spec, "dwmapi_in_ui", check_f07_ui_shell_spis, "Win32")


def check_t2_core_facade_qt_leak(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    return _run_mutated_static_oracle(spec, "core_facade_qt_leak", check_f08_core_facade, "Qt")


def check_t2_iedit_qwidget_leak(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    return _run_mutated_static_oracle(spec, "iedit_qwidget_leak", check_f08_edit_operation_base, "QWidget")


def check_t2_shader_ubo_alignment(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    # Negative check on synthetic std430 shader
    mut_res = _run_mutated_static_oracle(spec, "bad_shader_ubo", check_f09_shaders_and_rhi_cmakelists, "std140")
    if mut_res.status != TestStatus.PASS:
        return mut_res
    # Positive check on actual repo shaders/headers
    return check_f09_shaders_and_rhi_cmakelists(ctx, spec)


def check_t2_model_assets_negative(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    r1 = _run_mutated_static_oracle(spec, "model_assets_v1_only", check_f10_model_assets_v2, "schemaVersion")
    if r1.status != TestStatus.PASS:
        return r1
    return _run_mutated_static_oracle(spec, "model_assets_missing_triplet", check_f10_model_assets_v2, "darwin-arm64")


def check_t2_bad_plist_rejected(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    return _run_mutated_static_oracle(spec, "bad_plist", check_f12_macos_resources, "CFBundleDocumentTypes")


def check_t2_bad_desktop_xml_rejected(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    return _run_mutated_static_oracle(spec, "bad_desktop_xml", check_f13_linux_desktop_mime, "image/jxl")


def check_t2_bad_harmony_json5(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    return _run_mutated_static_oracle(spec, "bad_harmony_json5", check_f14_harmony_json5, "JSON5")


def check_t2_harmony_qt_x11_scan(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    mut_res = _run_mutated_static_oracle(spec, "harmony_qt_leak", check_f14_harmony_napi_cpp, "Qt6::Widgets")
    if mut_res.status != TestStatus.PASS:
        return mut_res
    return check_f14_harmony_napi_cpp(ctx, spec)


def check_t2_harmony_cpu_fallback_scan(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    # Verify synthetic missing fallback is rejected AND real harmony/ has Vulkan/GLES3/CPU + NNRt/CPU fallback
    with tempfile.TemporaryDirectory(prefix="janus-e2e-mut-") as td:
        tmp_root = fixtures.create_synthetic_repo(Path(td), variant="harmony_missing_fallback")
        rc_txt = strip_cpp((tmp_root / "harmony/entry/src/main/cpp/NapiCanvasRenderer.cpp").read_text(encoding="utf-8"), keep_strings=True)
        if "CPU" in rc_txt or "NativeWindowRequestBuffer" in rc_txt:
            return _fail(spec, t0, "Synthetic negative fixture unexpectedly contained CPU fallback", harmony_device_verified=False)

    renderer_candidates = list((ctx.repo_root / "harmony").rglob("NapiCanvasRenderer.cpp")) if (ctx.repo_root / "harmony").is_dir() else []
    ai_candidates = list((ctx.repo_root / "harmony").rglob("NapiAiBridge.cpp")) if (ctx.repo_root / "harmony").is_dir() else []
    if not renderer_candidates or not ai_candidates:
        return _fail(spec, t0, "Missing NapiCanvasRenderer.cpp or NapiAiBridge.cpp in harmony/", harmony_device_verified=False)
    r_txt = strip_cpp(renderer_candidates[0].read_text(encoding="utf-8", errors="replace"), keep_strings=True)
    a_txt = strip_cpp(ai_candidates[0].read_text(encoding="utf-8", errors="replace"), keep_strings=True)
    if ("CPU" not in r_txt and "NativeWindowRequestBuffer" not in r_txt) or ("CPU" not in a_txt and "cpu" not in a_txt):
        return _fail(spec, t0, "HarmonyOS N-API renderer/AI missing CPU fallback path", harmony_device_verified=False)
    return _pass(spec, t0, "HarmonyOS N-API renderer and AI CPU fallbacks verified (static-only)", harmony_device_verified=False)


def check_t2_harmony_a11y_schema_scan(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    mut_res = _run_mutated_static_oracle(spec, "harmony_missing_a11y", check_f14_harmony_arkts_ui, "accessibilityText")
    if mut_res.status != TestStatus.PASS:
        return mut_res
    return check_f14_harmony_arkts_ui(ctx, spec)


def check_t2_harmony_theme_mismatch(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    mut_res = _run_mutated_static_oracle(spec, "harmony_theme_mismatch", check_f14_theme_tokens_sync, "Stage")
    if mut_res.status != TestStatus.PASS:
        return mut_res
    return check_f14_theme_tokens_sync(ctx, spec)


def check_t2_bad_ci_yml_rejected(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    return _run_mutated_static_oracle(spec, "bad_ci_yml", check_f15_ci_workflows_and_manifest, "dependency-boundaries")


def check_t3_facade_harmony_napi_contract(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    r1 = check_f08_core_facade(ctx, spec)
    if r1.status != TestStatus.PASS:
        return _fail(spec, t0, f"F08 CoreFacade check failed: {r1.message}", harmony_device_verified=False)
    r2 = check_f08_edit_operation_base(ctx, spec)
    if r2.status != TestStatus.PASS:
        return _fail(spec, t0, f"F08 IEditOperationBase check failed: {r2.message}", harmony_device_verified=False)
    r3 = check_f14_harmony_napi_cpp(ctx, spec)
    if r3.status != TestStatus.PASS:
        return _fail(spec, t0, f"F14 N-API check failed: {r3.message}", harmony_device_verified=False)
    r4 = check_f14_harmony_arkts_ui(ctx, spec)
    if r4.status != TestStatus.PASS:
        return _fail(spec, t0, f"F14 ArkTS check failed: {r4.message}", harmony_device_verified=False)

    # Verify N-API bridges include CoreFacade.h and IEditOperationBase.h and ArkTS PluginParamSheet covers all 7 schema controls.
    napi_dir = ctx.repo_root / "harmony" / "entry" / "src" / "main" / "cpp"
    included_headers = set()
    for p in napi_dir.rglob("*"):
        if not (p.is_file() and p.suffix.lower() in SOURCE_EXTENSIONS):
            continue
        cleaned = strip_cpp(p.read_text(encoding="utf-8", errors="ignore"), keep_strings=True, keep_raw_strings=False)
        for inc in _CPP_INCLUDE_RE.findall(cleaned):
            included_headers.add(Path(inc).name)
    if "CoreFacade.h" not in included_headers or not any(
        h in included_headers for h in ("IEditOperationBase.h", "IEditOperation.h")
    ):
        return _fail(spec, t0, "N-API bridge does not include CoreFacade.h and IEditOperationBase.h", harmony_device_verified=False)
    sheet = ctx.repo_root / "harmony" / "entry" / "src" / "main" / "ets" / "components" / "PluginParamSheet.ets"
    sheet_txt = sheet.read_text(encoding="utf-8", errors="replace")
    missing_controls = [c for c in ("slider", "toggle", "enum", "color", "cropRect", "point2d", "file") if c not in sheet_txt]
    if missing_controls:
        return _fail(spec, t0, f"PluginParamSheet.ets missing schema controls: {missing_controls}", harmony_device_verified=False)
    return _pass(spec, t0, "CoreFacade/IEditOperationBase <-> HarmonyOS N-API & PluginParamSheet schema contract verified (static-only)", harmony_device_verified=False)
