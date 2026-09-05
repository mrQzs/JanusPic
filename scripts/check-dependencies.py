#!/usr/bin/env python3
"""Check literal C/C++ includes against the project's dependency policy.

No Qt/compiler/third-party Python packages required. CMake target edges, source
sharing and include directories are additionally checked during configuration.
"""

import argparse
import json
from pathlib import Path
import re
import sys


SOURCE_EXTENSIONS = {".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx", ".inl"}
INCLUDE = re.compile(r'^[ \t]*#[ \t]*include[ \t]*[<"]([^>"\n]+)[>"]', re.MULTILINE)
# Preserve newlines for diagnostics. Strings are matched before comments so
# URLs, quoted comment delimiters and embedded sample code do not confuse us.
LEXEME = re.compile(
    r'R"(?P<delimiter>[^\s()\\]{0,16})\(.*?\)(?P=delimiter)"'
    r'|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\''
    r'|//[^\n]*|/\*.*?\*/', re.DOTALL
)


def strip_comments(text):
    def replace(match):
        value = match.group()
        if value.startswith(("//", "/*", 'R"')):
            return re.sub(r"[^\n]", " ", value)
        return value
    return LEXEME.sub(replace, text)


class BoundaryChecker:
    def __init__(self, root, policy):
        self.root = Path(root).resolve()
        self.policy = policy
        self.layers = policy["layers"]
        self.exceptions = policy["exceptions"]
        self.files = sorted(
            path for spec in self.layers.values()
            for path in (self.root / spec["root"]).rglob("*")
            if path.is_file() and path.suffix.lower() in SOURCE_EXTENSIONS
        )
        self.by_name = {}
        for path in self.files:
            self.by_name.setdefault(path.name, []).append(path)

    def relative(self, path):
        return path.resolve().relative_to(self.root).as_posix()

    def owner(self, path):
        try:
            relative = self.relative(path)
        except ValueError:
            return None, None
        for layer, spec in self.layers.items():
            root = spec["root"]
            if relative == root or relative.startswith(root + "/"):
                owner = "/".join(relative.split("/")[:2]) if layer == "plugins" else root
                return layer, owner
        return None, None

    def resolve_include(self, source, include):
        include = include.replace("\\", "/")
        # Header namespace mapping also handles generated export headers which
        # do not exist until CMake configuration.
        for spec in self.layers.values():
            prefix = spec["headers"]
            if prefix and include.startswith(prefix + "/"):
                return [self.root / spec["root"] / "include" / include]
        candidates = [source.parent / include, self.root / include]
        _, owner = self.owner(source)
        candidates += [self.root / owner / folder / include for folder in ("src", "include")]
        for path in candidates:
            if path.is_file():
                return [path.resolve()]
        # Detect bare private includes (e.g. ImageView.h) made reachable by a
        # cross-module include directory. Multiple matches are checked too.
        return self.by_name.get(Path(include).name, [])

    def check(self):
        errors = []
        used_exceptions = set()
        for source in self.files:
            layer, owner = self.owner(source)
            if layer == "tests":
                continue
            relative = self.relative(source)
            text = strip_comments(source.read_text(encoding="utf-8-sig"))
            for match in INCLUDE.finditer(text):
                include = match.group(1)
                line = text.count("\n", 0, match.start()) + 1
                if layer == "shell" and re.match(r"Q[A-Z]|Qt[A-Za-z0-9]*/", include):
                    errors.append(f"{relative}:{line}: Shell must not include Qt ({include})")
                for target in self.resolve_include(source, include):
                    dependency, dependency_owner = self.owner(target)
                    if not dependency:
                        continue
                    target_relative = self.relative(target)
                    exception = next((i for i, entry in enumerate(self.exceptions)
                                      if entry["kind"] == "include" and entry["consumer"] == relative
                                      and entry["path"] == target_relative), None)
                    if exception is not None:
                        used_exceptions.add(exception)
                        continue
                    public = target_relative.startswith(dependency_owner + "/include/")
                    own = owner == dependency_owner
                    if not own and (dependency not in self.layers[layer]["allows"] or not public):
                        errors.append(f"{relative}:{line}: forbidden include {include} "
                                      f"({owner} -> {target_relative})")
                    elif own and relative.startswith(owner + "/include/") and not public:
                        errors.append(f"{relative}:{line}: public header exposes private header {include}")
        for i, entry in enumerate(self.exceptions):
            if not entry.get("reason", "").strip():
                errors.append(f"policy: exception {i} requires a reason")
            if entry["kind"] == "include" and i not in used_exceptions:
                errors.append(f"policy: stale include exception {entry['consumer']} -> {entry['path']}")
        return sorted(set(errors))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[1])
    args = parser.parse_args()
    policy = json.loads((args.root / "cmake/dependency-boundaries.json").read_text(encoding="utf-8"))
    checker = BoundaryChecker(args.root, policy)
    errors = checker.check()
    if errors:
        print("Dependency boundary violations:\n" + "\n".join(errors), file=sys.stderr)
        return 1
    print(f"Dependency boundaries passed ({len(checker.files)} C/C++ files; "
          f"{len(policy['exceptions'])} documented exceptions).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
