"""Static CMake guard tests for JANUS_AI_RUNTIME_HINT in tests/CMakeLists.txt."""

from __future__ import annotations

from pathlib import Path
import re
import unittest


REPO_ROOT = Path(__file__).resolve().parents[2]
TESTS_CMAKE = REPO_ROOT / "tests" / "CMakeLists.txt"


def find_dll_hint_violations(cmake_text: str) -> list[str]:
    """Return violations where _janus_ai_runtime_hint or _janus_ort_win uses .dll outside if(WIN32)."""
    violations: list[str] = []
    if "_janus_ai_runtime_hint" not in cmake_text:
        return ["Missing _janus_ai_runtime_hint definition"]

    branch_stack: list[str] = []
    saw_empty_init = False
    for lineno, raw_line in enumerate(cmake_text.splitlines(), start=1):
        stripped = raw_line.split("#", 1)[0].strip()
        if not stripped:
            continue

        m_if = re.match(r"^if\s*\((.*)\)$", stripped, flags=re.IGNORECASE)
        m_elseif = re.match(r"^elseif\s*\((.*)\)$", stripped, flags=re.IGNORECASE)
        m_else = re.match(r"^else\s*\(.*\)$", stripped, flags=re.IGNORECASE)
        m_endif = re.match(r"^endif\s*\(.*\)$", stripped, flags=re.IGNORECASE)

        if m_if:
            branch_stack.append(m_if.group(1).strip())
            continue
        if m_elseif:
            if branch_stack:
                branch_stack[-1] = m_elseif.group(1).strip()
            continue
        if m_else:
            if branch_stack:
                branch_stack[-1] = f"NOT({branch_stack[-1]})"
            continue
        if m_endif:
            if branch_stack:
                branch_stack.pop()
            continue

        if re.search(r"set\s*\(\s*_janus_ai_runtime_hint\s+\"\"\s*\)", stripped):
            saw_empty_init = True

        if ("_janus_ai_runtime_hint" in stripped or "_janus_ort_win" in stripped) and ".dll" in stripped.lower():
            if not branch_stack or branch_stack[-1] != "WIN32":
                cond = branch_stack[-1] if branch_stack else "<unconditional>"
                violations.append(f"line {lineno}: .dll assigned under condition {cond!r}: {stripped}")

    if not saw_empty_init:
        violations.append('Missing unconditional empty initialization set(_janus_ai_runtime_hint "")')
    return violations


class AiRuntimeHintCmakeTests(unittest.TestCase):
    def test_tests_cmake_does_not_leak_dll_hint_outside_win32(self):
        cmake_text = TESTS_CMAKE.read_text(encoding="utf-8")
        violations = find_dll_hint_violations(cmake_text)
        self.assertEqual(violations, [])

        self.assertIn("elseif(APPLE)", cmake_text)
        self.assertIn("elseif(UNIX)", cmake_text)
        self.assertIn("libonnxruntime.dylib", cmake_text)
        self.assertIn("libonnxruntime.so", cmake_text)

    def test_validator_rejects_unconditional_or_unix_dll_assignment(self):
        bad_unconditional = '''
set(_janus_ai_runtime_hint "${CMAKE_SOURCE_DIR}/3rdparty/ai-assets/onnxruntime-win-x64-1.31.0/lib/onnxruntime.dll")
'''
        self.assertTrue(find_dll_hint_violations(bad_unconditional))

        bad_unix = '''
set(_janus_ai_runtime_hint "")
if(UNIX)
    set(_janus_ai_runtime_hint "${CMAKE_SOURCE_DIR}/onnxruntime.dll")
endif()
'''
        self.assertTrue(find_dll_hint_violations(bad_unix))


if __name__ == "__main__":
    unittest.main()
