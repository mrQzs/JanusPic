#!/usr/bin/env python3
"""CLI runner for JanusPic opaque-box cross-platform E2E suite (Tiers 1-4)."""

from __future__ import annotations

import argparse
import datetime
import json
from pathlib import Path
import sys
import tempfile
from typing import Any, Dict, List, Optional, Sequence, Tuple, Union

# Allow running both as `python -m scripts.e2e_cross_platform.run_e2e` and
# directly as `python scripts/e2e_cross_platform/run_e2e.py`.
if __package__ is None or __package__ == "":
    _pkg_parent = str(Path(__file__).resolve().parents[2])
    if _pkg_parent not in sys.path:
        sys.path.insert(0, _pkg_parent)
    from scripts.e2e_cross_platform import remote_ssh
    from scripts.e2e_cross_platform.models import (
        HARMONY_CAVEAT_TEXT,
        HARMONY_DEVICE_VERIFIED,
        RUNTIME_ENV_SCOPES,
        VALID_ENV_TARGETS,
        VALID_FEATURES,
        CaseResult,
        RunContext,
        TestCaseSpec,
        TestStatus,
        detect_host_env,
        make_result,
    )
    from scripts.e2e_cross_platform.registry import build_registry
else:
    from . import remote_ssh
    from .models import (
        HARMONY_CAVEAT_TEXT,
        HARMONY_DEVICE_VERIFIED,
        RUNTIME_ENV_SCOPES,
        VALID_ENV_TARGETS,
        VALID_FEATURES,
        CaseResult,
        RunContext,
        TestCaseSpec,
        TestStatus,
        detect_host_env,
        make_result,
    )
    from .registry import build_registry


def parse_tiers(raw: str) -> List[int]:
    if raw.strip().lower() == "all":
        return [1, 2, 3, 4]
    tiers: List[int] = []
    for part in raw.split(","):
        p = part.strip()
        if p not in ("1", "2", "3", "4"):
            raise ValueError(f"Invalid --tier value '{p}' (expected 1,2,3,4 or all)")
        val = int(p)
        if val not in tiers:
            tiers.append(val)
    if not tiers:
        raise ValueError("Empty --tier selection")
    return sorted(tiers)


def filter_cases(
    cases: Sequence[TestCaseSpec],
    tiers: Sequence[int],
    feature: Optional[str],
    case_id: Optional[str],
) -> List[TestCaseSpec]:
    out: List[TestCaseSpec] = []
    for spec in cases:
        if spec.tier not in tiers:
            continue
        if feature and spec.feature_id != feature:
            continue
        if case_id and case_id != spec.case_id and case_id not in spec.case_id:
            continue
        out.append(spec)
    return out


def _execute_local_cases(
    ctx: RunContext,
    specs: Sequence[TestCaseSpec],
    local_active_scopes: Tuple[str, ...],
) -> List[CaseResult]:
    results: List[CaseResult] = []
    for spec in specs:
        in_scope = any(sc in local_active_scopes for sc in spec.env_scopes)
        if not in_scope:
            if ctx.target_env == "current":
                status = TestStatus.FAIL if ctx.strict else TestStatus.NOT_APPLICABLE_ON_HOST
                msg = (
                    f"Case {spec.case_id} requires {','.join(spec.env_scopes)} "
                    f"(not available on host '{ctx.host_env}'"
                    + ("; forbidden by --strict" if ctx.strict else "")
                    + ")"
                )
                results.append(make_result(spec, status, msg))
            continue

        try:
            res = spec.check_fn(ctx, spec)
        except Exception as exc:
            res = make_result(spec, TestStatus.FAIL, f"Unhandled exception: {exc}")
        results.append(res)
    return results


def _collect_remote_errors(rep: Dict[str, Any], remote_env: str, out_errors: List[str]) -> None:
    if rep.get("remote_error"):
        out_errors.append(str(rep["remote_error"]))
    for gerr in rep.get("gateErrors", []) or []:
        out_errors.append(f"[{remote_env}] {gerr}")
    remote_rc = rep.get("remote_returncode", 0)
    remote_cases = rep.get("cases", []) or []
    remote_failed = sum(1 for c in remote_cases if c.get("status") == TestStatus.FAIL.value)
    if remote_rc and remote_failed == 0 and not rep.get("remote_error") and not rep.get("gateErrors"):
        out_errors.append(f"Remote execution on {remote_env} exited {remote_rc} with 0 failing cases")


def run_suite(
    tiers: Sequence[int],
    target_env: str,
    repo_root: Path,
    build_dir: Optional[Union[Path, str]],
    strict: bool,
    remote_repo_dir: Optional[str],
    feature: Optional[str],
    case_id: Optional[str],
) -> Tuple[int, Dict[str, Any]]:
    host_env = detect_host_env()
    all_specs = build_registry()
    selected_specs = filter_cases(all_specs, tiers, feature, case_id)
    tiers_arg = ",".join(str(t) for t in tiers)

    results_dicts: List[Dict[str, Any]] = []
    remote_errors: List[str] = []
    raw_build_dir: Optional[str] = str(build_dir) if build_dir else None
    report_build_dir: Optional[str] = raw_build_dir

    with tempfile.TemporaryDirectory(prefix="janus-e2e-run-") as td:
        temp_root = Path(td)

        if target_env in ("linux", "macos-x64", "macos-arm64") and target_env != host_env:
            rep = remote_ssh.dispatch_remote_run(
                env_name=target_env,
                tiers=tiers_arg,
                strict=strict,
                remote_repo_dir=remote_repo_dir,
                build_dir=raw_build_dir,
                feature=feature,
                case_id=case_id,
            )
            _collect_remote_errors(rep, target_env, remote_errors)
            results_dicts.extend(rep.get("cases", []))
        elif target_env == "windows" and host_env != "windows":
            remote_errors.append(f"Cannot execute Windows runtime checks from host '{host_env}'")
        elif target_env == "all":
            local_build_dir = (
                (build_dir if isinstance(build_dir, Path) else Path(build_dir)).expanduser().resolve()
                if build_dir
                else None
            )
            report_build_dir = str(local_build_dir) if local_build_dir else None
            # 1. Local static + current host runtime
            local_scopes = ("repo-static", "harmony-static", host_env)
            ctx = RunContext(
                repo_root=repo_root,
                build_dir=local_build_dir,
                target_env="all",
                host_env=host_env,
                strict=strict,
                temp_root=temp_root,
                remote_repo_dir=remote_repo_dir,
            )
            for res in _execute_local_cases(ctx, selected_specs, local_scopes):
                if res.status != TestStatus.NOT_APPLICABLE_ON_HOST:
                    results_dicts.append(res.to_dict())

            # 2. Dispatch other runtime targets via WSL / SSH
            for remote_env in RUNTIME_ENV_SCOPES:
                if remote_env == host_env:
                    continue
                if remote_env == "windows":
                    remote_errors.append(f"Cannot execute Windows runtime checks remotely from '{host_env}'")
                    continue
                rep = remote_ssh.dispatch_remote_run(
                    env_name=remote_env,
                    tiers=tiers_arg,
                    strict=strict,
                    remote_repo_dir=remote_repo_dir,
                    build_dir=None,
                    feature=feature,
                    case_id=case_id,
                )
                _collect_remote_errors(rep, remote_env, remote_errors)
                for c in rep.get("cases", []):
                    # Avoid duplicating static checks already run locally unless remote-specific failure
                    if c.get("env_scope") not in ("repo-static", "harmony-static"):
                        results_dicts.append(c)
        else:
            local_build_dir = (
                (build_dir if isinstance(build_dir, Path) else Path(build_dir)).expanduser().resolve()
                if build_dir
                else None
            )
            report_build_dir = str(local_build_dir) if local_build_dir else None
            if target_env == "repo-static":
                local_scopes = ("repo-static",)
            elif target_env == "harmony-static":
                local_scopes = ("harmony-static",)
            elif target_env in RUNTIME_ENV_SCOPES:
                local_scopes = (target_env,)
            else:  # "current"
                local_scopes = ("repo-static", "harmony-static", host_env)

            ctx = RunContext(
                repo_root=repo_root,
                build_dir=local_build_dir,
                target_env=target_env,
                host_env=host_env,
                strict=strict,
                temp_root=temp_root,
                remote_repo_dir=remote_repo_dir,
            )
            for res in _execute_local_cases(ctx, selected_specs, local_scopes):
                results_dicts.append(res.to_dict())

    passed = sum(1 for c in results_dicts if c["status"] == TestStatus.PASS.value)
    failed = sum(1 for c in results_dicts if c["status"] == TestStatus.FAIL.value)
    not_app = sum(1 for c in results_dicts if c["status"] == TestStatus.NOT_APPLICABLE_ON_HOST.value)
    executed = passed + failed

    gate_errors: List[str] = list(remote_errors)
    if executed == 0:
        gate_errors.append("Zero test cases executed in selected scope")
    if strict and not feature and not case_id:
        for t in tiers:
            t_exec = sum(
                1
                for c in results_dicts
                if c["tier"] == t and c["status"] in (TestStatus.PASS.value, TestStatus.FAIL.value)
            )
            if t_exec == 0:
                gate_errors.append(f"--strict requires >=1 executed case in Tier {t}")

    exit_code = 0 if (failed == 0 and not gate_errors) else 1
    report: Dict[str, Any] = {
        "schema": 1,
        "timestampUtc": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "host": host_env,
        "env": target_env,
        "tiers": list(tiers),
        "strict": strict,
        "repoRoot": str(repo_root),
        "buildDir": report_build_dir,
        "harmony_device_verified": HARMONY_DEVICE_VERIFIED,
        "harmony_verification_caveat": HARMONY_CAVEAT_TEXT,
        "summary": {
            "total": len(results_dicts),
            "executed": executed,
            "pass": passed,
            "fail": failed,
            "not_applicable": not_app,
        },
        "gateErrors": gate_errors,
        "cases": results_dicts,
    }
    return exit_code, report


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = argparse.ArgumentParser(
        description="JanusPic Cross-Platform Opaque-Box E2E Suite (Tiers 1-4)"
    )
    parser.add_argument("--tier", default="all", help="1, 2, 3, 4, all, or comma list (e.g. 1,2)")
    parser.add_argument("--env", default="current", help=f"Target env: {', '.join(VALID_ENV_TARGETS)}")
    parser.add_argument("--build-dir", type=str, default=None, help="Path to CMake build directory")
    parser.add_argument("--strict", action="store_true", help="Fail on missing artifacts or skipped target checks")
    parser.add_argument("--report-json", type=Path, default=None, help="Output JSON report path")
    parser.add_argument("--json-stdout", action="store_true", help="Print full JSON report to stdout")
    parser.add_argument("--remote-repo-dir", default=None, help="Repo path on remote WSL/macOS host")
    parser.add_argument(
        "--repo-root",
        type=Path,
        default=Path(__file__).resolve().parents[2],
        help="Repository root path",
    )
    parser.add_argument("--feature", default=None, help="Optional feature filter (F01..F15)")
    parser.add_argument("--case-id", default=None, help="Optional case ID or substring filter")

    args = parser.parse_args(argv)

    try:
        tiers = parse_tiers(args.tier)
    except ValueError as exc:
        print(f"Argument error: {exc}", file=sys.stderr)
        return 2

    if args.env not in VALID_ENV_TARGETS:
        print(f"Argument error: invalid --env '{args.env}' (expected one of {VALID_ENV_TARGETS})", file=sys.stderr)
        return 2

    if args.feature is not None and args.feature not in VALID_FEATURES:
        print(f"Argument error: invalid --feature '{args.feature}' (expected F01..F15)", file=sys.stderr)
        return 2

    repo_root = args.repo_root.resolve()
    if not repo_root.is_dir():
        print(f"Argument error: --repo-root does not exist: {repo_root}", file=sys.stderr)
        return 2

    exit_code, report = run_suite(
        tiers=tiers,
        target_env=args.env,
        repo_root=repo_root,
        build_dir=args.build_dir,
        strict=bool(args.strict),
        remote_repo_dir=args.remote_repo_dir,
        feature=args.feature,
        case_id=args.case_id,
    )

    if args.report_json is not None:
        args.report_json.parent.mkdir(parents=True, exist_ok=True)
        args.report_json.write_text(json.dumps(report, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")

    if args.json_stdout:
        print(json.dumps(report, ensure_ascii=False))
    else:
        s = report["summary"]
        print(
            f"[JanusPic E2E] env={report['env']} host={report['host']} tiers={report['tiers']} "
            f"strict={report['strict']} | PASS={s['pass']} FAIL={s['fail']} N/A={s['not_applicable']} "
            f"| harmony_device_verified={report['harmony_device_verified']}"
        )
        print(f"Note: {report['harmony_verification_caveat']}")
        for err in report["gateErrors"]:
            print(f"  GATE ERROR: {err}", file=sys.stderr)
        for c in report["cases"]:
            if c["status"] == TestStatus.FAIL.value:
                print(f"  FAIL {c['case_id']} ({c['feature_id']}): {c['message']}")

    return exit_code


if __name__ == "__main__":
    sys.exit(main())
