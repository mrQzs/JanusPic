#!/usr/bin/env python3
"""Repeatable, fail-closed JanusPic performance runs (Python standard library).

Prepare once, outside every measured process:
  python scripts/run-perf.py --exe build/vs-x64/bin/Release/tPerfBenchmark.exe \
    --fixtures build/perf-fixtures --prepare-only --output build/perf-prepare
Reuse the exact inputs; each --scene glob match runs in a fresh process:
  python scripts/run-perf.py --exe ... --fixtures build/perf-fixtures \
    --output build/perf-baseline --scene 'nav/*' --scene 'edit/*'
Add --ui-exe ... (native Windows), or --ai-exe ... --ai-model-root ...
--ai-image ... (3 fresh runs/operation; general requires --ai-scene general).
Use --ai-assets ... during preparation to verify/copy already-downloaded models.
Use --trace off with a NEW output directory for tracing overhead A/B. This does
not purge the OS file cache or emulate a machine with 8 GiB RAM. GUI offscreen
runs require --allow-offscreen and remain explicitly invalid for performance.
Test collection defaults to gzip timelines; use --timeline-compression plain
when measuring older builds that only export trace.json.
"""
from __future__ import annotations

import argparse
import base64
import csv
import ctypes
import datetime as dt
import fnmatch
import gzip
import hashlib
import json
import math
import os
from pathlib import Path, PurePosixPath
import platform
import re
import shutil
import subprocess
import sys
import time
import zlib


class RunError(RuntimeError):
    pass


MAX_TIMELINE_JSON_BYTES = 256 * 1024 * 1024


def utc_now():
    return dt.datetime.now(dt.timezone.utc).isoformat()


def sha256(path):
    digest = hashlib.sha256()
    with Path(path).open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def write_json(path, value):
    path = Path(path)
    temporary = path.with_name(path.name + ".tmp")
    temporary.write_text(json.dumps(value, indent=2, ensure_ascii=False, allow_nan=False) + "\n", encoding="utf-8")
    temporary.replace(path)


def write_timeline(path, value):
    path = Path(path)
    if not path.name.endswith(".gz"):
        write_json(path, value)
        return
    temporary = path.with_name(path.name + ".tmp")
    # Analysis runs after the benchmark exits. Stream JSON directly to gzip so
    # merged output neither creates a large plain file nor belongs to a measured
    # process's 64 MiB diagnostic receipt budget.
    with gzip.open(temporary, "wt", encoding="utf-8", compresslevel=1) as stream:
        json.dump(value, stream, indent=2, ensure_ascii=False, allow_nan=False)
        stream.write("\n")
    temporary.replace(path)


def read_json(path):
    try:
        return json.loads(Path(path).read_text(encoding="utf-8-sig"), parse_constant=lambda s: (_ for _ in ()).throw(ValueError(s)))
    except (OSError, ValueError) as error:
        raise RunError(f"Missing or invalid JSON {path}: {error}") from error


def timeline_path(raw_path, header=None):
    """Require one export, never silently ignore a second unbudgeted timeline."""
    raw_path = Path(raw_path)
    choices = [raw_path.with_name(name) for name in ("trace.json", "trace.json.gz")]
    existing = [path for path in choices if path.is_file()]
    if len(existing) != 1:
        raise RunError(f"Expected exactly one plain or gzip timeline beside {raw_path}")
    path = existing[0]
    declared = (header or {}).get("timelineCompression")
    actual = "gzip-members" if path.name.endswith(".gz") else "none"
    if declared is not None and declared != actual:
        raise RunError(f"Timeline compression differs from raw header: {path}")
    return path


def read_timeline(path):
    """Bound decoded JSON and verify every gzip member's trailer/CRC to EOF.

    GzipFile supports concatenated members emitted by the bounded exporter.
    Asking for one byte past the limit both detects expansion bombs and forces
    trailer validation when the decoded document is exactly at the limit.
    """
    path = Path(path)
    try:
        opener = gzip.open if path.name.endswith(".gz") else open
        with opener(path, "rb") as stream:
            payload = stream.read(MAX_TIMELINE_JSON_BYTES + 1)
        if len(payload) > MAX_TIMELINE_JSON_BYTES:
            raise RunError(f"Timeline JSON exceeds {MAX_TIMELINE_JSON_BYTES} decoded bytes: {path}")
        value = json.loads(payload.decode("utf-8-sig"),
                           parse_constant=lambda s: (_ for _ in ()).throw(ValueError(s)))
        if not isinstance(value, dict):
            raise RunError(f"Timeline JSON must be an object: {path}")
        return value
    except (OSError, EOFError, ValueError, zlib.error) as error:
        raise RunError(f"Missing, corrupt or truncated timeline {path}: {error}") from error


def positive_integer(value):
    return isinstance(value, int) and not isinstance(value, bool) and value > 0


def validate_manifest(root, name="fixture-manifest.json", expected_count=None):
    """Hash every declared file in the runner, outside measurement processes."""
    root = Path(root).resolve(strict=True)
    path = root / name
    manifest = read_json(path)
    entries = manifest.get("entries")
    if manifest.get("schema") != 1 or not isinstance(entries, list) or not entries:
        raise RunError(f"Unsupported or empty fixture manifest: {path}")
    if expected_count is not None and len(entries) != expected_count:
        raise RunError(f"Incomplete fixture manifest: expected {expected_count}, got {len(entries)}")
    if name == "fixture-manifest.json" and manifest.get("generator") != "janus-perf-v2":
        raise RunError("Fixture generator mismatch; prepare a fresh corpus")
    seen, total = set(), 0
    for entry in entries:
        relative = entry.get("path", "") if isinstance(entry, dict) else ""
        parts = PurePosixPath(relative).parts
        if (not relative or relative in seen or "\\" in relative or ":" in relative
                or relative.startswith("/") or any(p in (".", "..") for p in relative.split("/"))
                or "/".join(parts) != relative):
            raise RunError(f"Unsafe or repeated fixture path: {relative!r}")
        seen.add(relative)
        fixture = (root / relative).resolve(strict=True)
        if not fixture.is_relative_to(root) or not fixture.is_file():
            raise RunError(f"Fixture escapes corpus: {relative}")
        if (not all(positive_integer(entry.get(key)) for key in ("size", "width", "height"))
                or entry.get("channelBits") not in (8, 16)
                or not re.fullmatch(r"[a-f0-9]{64}", entry.get("sha256", ""))):
            raise RunError(f"Invalid fixture dimensions/depth/hash: {relative}")
        if fixture.stat().st_size != entry["size"] or sha256(fixture) != entry["sha256"]:
            raise RunError(f"Fixture content mismatch: {relative}")
        total += entry["size"]
    return {"path": str(path), "sha256": sha256(path), "fileCount": len(entries), "encodedBytes": total}


def run_process(command, log, env=None, timeout=900):
    """No shell; preserve full child output and explicit timeout/nonzero failures."""
    command = [str(argument) for argument in command]
    started = time.monotonic()
    with Path(log).open("w", encoding="utf-8") as output:
        output.write(json.dumps({"command": command, "startedAt": utc_now()}, ensure_ascii=False) + "\n")
        output.flush()
        child = subprocess.Popen(command, stdout=output, stderr=subprocess.STDOUT, env=env)
        try:
            child.wait(timeout=timeout)
        except subprocess.TimeoutExpired as error:
            # Reap workers too, so a failed AI run cannot contaminate the next
            # independent process. No timed-out sample is accepted.
            if os.name == "nt":
                subprocess.run(["taskkill", "/PID", str(child.pid), "/T", "/F"], stdout=output,
                               stderr=subprocess.STDOUT, check=False, timeout=30)
            if child.poll() is None:
                child.kill()
            child.wait(timeout=30)
            raise RunError(f"Process timeout after {timeout}s; see {log}") from error
    if child.returncode:
        raise RunError(f"Process exited {child.returncode}; see {log}")
    return {"command": command, "wallSeconds": time.monotonic() - started, "exitCode": child.returncode}


def numeric(value):
    return isinstance(value, (float, int)) and not isinstance(value, bool) and math.isfinite(value) and value >= 0


def validate_result(kind, scene, report, trace_enabled, allow_offscreen=False):
    if not isinstance(report, dict):
        raise RunError("Benchmark result must be an object")
    if kind == "core":
        samples = report.get("samples")
        if (report.get("complete") is not True or report.get("scene") != scene
                or not isinstance(samples, list) or not samples
                or report.get("sampleCount") != len(samples)
                or any(not numeric(s.get("elapsedMs")) for s in samples)):
            raise RunError("Incomplete/empty core benchmark result")
        if scene.startswith("nav/") and len(samples) < 50:
            raise RunError("Navigation requires at least 50 samples")
        if bool(report.get("trace", {}).get("enabled")) != trace_enabled:
            raise RunError("Core tracing mode differs from requested A/B mode")
        return [float(sample["elapsedMs"]) for sample in samples]
    if kind == "ai":
        if (report.get("success") is not True or report.get("operation") != scene
                or not numeric(report.get("milliseconds"))
                or not all(positive_integer(report.get(k)) for k in ("output_width", "output_height"))
                or not all(re.fullmatch(r"[a-f0-9]{64}", report.get(k, ""))
                           for k in ("source_pixel_sha256", "output_pixel_sha256"))):
            raise RunError("AI inference failed or returned an empty/unhashed image")
        if trace_enabled and (report.get("trace_complete") is not True or report.get("trace_error")):
            raise RunError("AI trace is incomplete")
        return [float(report["milliseconds"])]
    if kind in ("ui", "tiff"):
        if (report.get("success") is not True or report.get("scenario" if kind == "ui" else "scene") != scene
                or not report.get("measurements") or bool(report.get("traceEnabled")) != trace_enabled):
            raise RunError("GUI benchmark did not complete")
        # Diagnostic GUI runs deliberately report performanceValid=false.  They
        # still need to pass structural validation so their trace and failure
        # evidence can be consumed; they are never included as timing samples.
        if kind == "ui" and not report.get("performanceValid") and not report.get("diagnosticOnly") and not allow_offscreen:
            raise RunError("GUI performance requires a native, visible Windows surface")
        if trace_enabled and (not report.get("traceComplete") or report.get("traceError") or report.get("droppedEvents")):
            raise RunError("GUI trace is incomplete")
        if any(not numeric(metric.get("value")) for metric in report["measurements"]):
            raise RunError("Invalid GUI measurement")
        return []  # Different GUI metrics must not be averaged together.
    raise RunError(f"Unknown benchmark kind: {kind}")


def raw_records(path):
    """Read plain records and bounded Qt qCompress NDJSON batches, losslessly."""
    with Path(path).open("rb") as stream:
        while line := stream.readline(128 * 1024):
            if not line.endswith(b"\n"):
                raise RunError(f"Incomplete or oversized raw record: {path}")
            item = json.loads(line)
            if not isinstance(item, dict):
                raise RunError("Raw trace record must be an object")
            if item.get("kind") != "batch":
                yield item
                continue
            if item.get("codec") != "qcompress-zlib":
                raise RunError("Unknown trace batch codec")
            encoded = base64.b64decode(item.get("data", ""), validate=True)
            expected = int.from_bytes(encoded[:4], "big")
            if len(encoded) < 5 or not 0 < expected <= 64 * 1024:
                raise RunError("Invalid trace batch size")
            decoder = zlib.decompressobj()
            payload = decoder.decompress(encoded[4:], expected + 1)
            if (len(payload) != expected or not decoder.eof or decoder.unused_data
                    or decoder.unconsumed_tail or not payload.endswith(b"\n")):
                raise RunError("Truncated, oversized or trailing trace batch data")
            for record in payload.splitlines():
                value = json.loads(record)
                if not isinstance(value, dict) or value.get("kind") in ("batch", "header", "footer"):
                    raise RunError("Invalid nested trace batch record")
                yield value


def validate_completion(raw_path, header):
    """Schema 2 exporters must attest final flushes, including worker exports.

    The timeline is written before its own final flush; its embedded status alone
    cannot prove that a later CSV/trace flush succeeded. completion.json is an
    atomic, last-written receipt, inside the same per-process output budget.
    """
    schema = header.get("schema", 1)
    if type(schema) is not int or schema not in (1, 2):
        raise RunError("Unsupported raw trace schema")
    if schema == 1:
        return None  # Historical test fixtures did not have final receipts.
    raw_path = Path(raw_path)
    path = raw_path.with_name("completion.json")
    try:
        if not path.is_file() or not 0 < path.stat().st_size <= 1024:
            raise RunError(f"Missing or oversized final trace receipt: {path}")
        receipt = read_json(path)
        if (not isinstance(receipt, dict) or type(receipt.get("schema")) is not int or receipt["schema"] != 1
                or receipt.get("complete") is not True or receipt.get("error") != ""
                or receipt.get("overflow") is not False
                or type(receipt.get("droppedEvents")) not in (str, int)
                or str(receipt["droppedEvents"]) != "0"):
            raise RunError(f"Trace export did not finish successfully: {path}")
        total = path.stat().st_size
        trace_path = timeline_path(raw_path, header)
        for field, actual in (("rawBytes", raw_path), ("traceBytes", trace_path),
                              ("summaryBytes", path.with_name("summary.csv"))):
            expected = receipt.get(field)
            if not positive_integer(expected) or not actual.is_file() or actual.stat().st_size != expected:
                raise RunError(f"Final trace file size mismatch: {actual}")
            total += expected
        budget = header.get("maxOutputBytes")
        if not positive_integer(budget) or budget > 64 * 1024 * 1024 or total > budget:
            raise RunError(f"Final trace files exceed the declared output budget: {path}")
        return {"path": str(path), "traceFile": trace_path.name,
                "totalBytes": total, "budgetBytes": budget, **receipt}
    except OSError as error:
        raise RunError(f"Cannot verify final trace receipt: {path}: {error}") from error


def merge_traces(output, require_ai_worker=False):
    """Same-machine QPC timestamps stay absolute. Prefer each PID's self samples.

    Host-observed child samples are useful if no child trace exists, but are
    discarded when that child provides its own sampling stream. Group sums
    remain labeled sampled_private_sum_not_unique_ram; never sum working sets.
    """
    output = Path(output)
    sources = []
    for raw_path in sorted(output.glob("trace/**/raw.ndjson")):
        records = raw_records(raw_path)
        header = next(records, {})
        if header:
            footer, process_samples, process_groups, operations = None, [], [], set()
            for item in records:
                if item.get("kind") == "footer":
                    footer = item
                elif item.get("kind") == "sample":
                    process_samples.append(item)
                elif item.get("kind") == "process_group":
                    process_groups.append(item)
                elif item.get("operationId") not in (None, "0", 0):
                    operations.add(str(item["operationId"]))
        if (header.get("kind") != "header" or not footer or footer.get("complete") is not True
                or footer.get("overflow") or int(footer.get("droppedEvents", 0))):
            raise RunError(f"Incomplete raw trace: {raw_path}")
        completion = validate_completion(raw_path, header)
        trace_path = timeline_path(raw_path, header)
        trace = read_timeline(trace_path)
        diagnostic = trace.get("janus", {})
        if (diagnostic.get("complete") is not True or diagnostic.get("overflow")
                or int(diagnostic.get("droppedEvents", 0))):
            raise RunError(f"Incomplete exported trace: {trace_path}")
        sources.append({"header": header, "trace": trace, "path": str(raw_path), "tracePath": trace_path,
                        "samples": process_samples, "groups": process_groups, "operations": operations,
                        "completion": completion})
    if not sources:
        raise RunError(f"Tracing requested but no trace output was produced: {output}")
    clocks = {source["header"].get("clock") for source in sources}
    if len(sources) > 1 and clocks != {"qpc_same_machine"}:
        raise RunError("Cannot merge cross-process traces without a shared QPC clock")
    if require_ai_worker:
        hosts = [s for s in sources if s["header"].get("role") == "ai-benchmark"]
        workers = [s for s in sources if s["header"].get("role") == "ai-worker"]
        if len(hosts) != 1 or not workers:
            raise RunError("AI trace requires one host and at least one complete ai-worker sidecar")
        for worker in workers:
            parent = str(worker["header"].get("parentId", "0"))
            if parent == "0" or parent not in hosts[0]["operations"]:
                raise RunError("AI worker trace parentId does not match a host operation")
    self_pids = {str(s["header"]["pid"]) for s in sources}
    events, removed = [], 0
    preferred_samples, groups = {}, []
    for source in sources:
        header, trace = source["header"], source["trace"]
        for event in trace.get("traceEvents", []):
            sampled = event.get("name") in ("process", "process_sample_unavailable")
            if sampled and str(event.get("pid")) != str(header["pid"]) and str(event.get("pid")) in self_pids:
                removed += 1
                continue
            events.append(event)
        for sample in source["samples"]:
            pid = str(sample.get("pid"))
            if pid != str(header["pid"]) and pid in self_pids:
                continue
            identity = (pid, str(sample.get("creationTime100ns", "unknown")))
            preferred_samples.setdefault(identity, []).append(sample)
        values = [group for group in source["groups"] if group.get("available") is True and numeric(group.get("privateSumBytes"))]
        peak = max(values, key=lambda group: group["privateSumBytes"], default=None)
        groups.append({"pid": header["pid"], "role": header.get("role"), "source": source["path"],
                       "availableSamples": len(values), "unavailableSamples": len(source["groups"]) - len(values),
                       "sampledPeakPrivateSumBytes": peak["privateSumBytes"] if peak else None,
                       "peakBatch": peak.get("batch") if peak else None,
                       "peakTimestampNs": peak.get("timestampNs") if peak else None,
                       "processCountAtPeak": peak.get("processCount") if peak else None})
    processes = []
    for (pid, instance), samples in sorted(preferred_samples.items()):
        samples.sort(key=lambda sample: sample.get("capturedNs", sample.get("timestampNs", 0)))
        row = {"pid": pid, "creationTime100ns": instance, "sampleCount": len(samples)}
        for target, source_key in (("sampledPeakPrivateBytes", "privateBytes"), ("sampledPeakWorkingSetBytes", "workingSetBytes"),
                                   ("processLifetimePeakPrivateBytes", "lifetimePeakPrivateBytes"),
                                   ("processLifetimePeakWorkingSetBytes", "lifetimePeakWorkingSetBytes")):
            values = [sample[source_key] for sample in samples if numeric(sample.get(source_key))]
            row[target] = max(values) if values else None
        for key in ("user100ns", "kernel100ns", "ioReadBytes", "ioWriteBytes", "ioOtherBytes",
                    "ioReadOperations", "ioWriteOperations", "ioOtherOperations"):
            values = [sample[key] for sample in samples if numeric(sample.get(key))]
            # Cumulative counters need two samples. One sample is unavailable,
            # never a falsely observed zero delta.
            row[key + "Delta"] = values[-1] - values[0] if len(values) >= 2 and values[-1] >= values[0] else None
        row["sampledCpuMs"] = ((row["user100nsDelta"] + row["kernel100nsDelta"]) / 10000
                               if row["user100nsDelta"] is not None and row["kernel100nsDelta"] is not None else None)
        for name in ("memory", "cpu", "io"):
            row[name + "UnavailableSamples"] = sum(sample.get(name + "Available") is not True for sample in samples)
        processes.append(row)
    events.sort(key=lambda event: event.get("ts", -1))
    compressed = any(source["tracePath"].name.endswith(".gz") for source in sources)
    merged_path = output / ("merged-trace.json.gz" if compressed else "merged-trace.json")
    info = {"schema": 1, "complete": True, "clocks": sorted(clocks), "sources": [s["path"] for s in sources],
            "path": str(merged_path), "timelineCompression": "gzip" if compressed else "plain",
            "resources": str(output / "resources.json"),
            "completionReceipts": [s["completion"] for s in sources if s["completion"] is not None],
            "removedDuplicateChildSamples": removed,
            "memorySemantics": "Per-PID self samples preferred. Working sets share pages; group private sum is not unique physical RAM."}
    write_timeline(merged_path, {"displayTimeUnit": "ms", "traceEvents": events, "janus": info})
    resource_report = {"schema": 1, "processes": processes, "processGroups": groups,
                       "memorySemantics": info["memorySemantics"],
                       "peakSemantics": "Sampled peaks can miss sub-interval transients. Process lifetime peaks may precede tracing. Group peaks use actual same-batch sums, never the sum of independent process peaks.",
                       "ioSemantics": "Process logical I/O includes diagnostic writes; it is not physical disk I/O. Deltas cover first-to-last available sample."}
    write_json(output / "resources.json", resource_report)
    for name, rows in (("process-resources.csv", processes), ("process-group-resources.csv", groups)):
        with (output / name).open("w", newline="", encoding="utf-8") as stream:
            columns = list(rows[0]) if rows else ["pid"]
            writer = csv.DictWriter(stream, fieldnames=columns)
            writer.writeheader(); writer.writerows(rows)
    return info


def machine_metadata():
    info = {"platform": platform.platform(), "architecture": platform.machine(), "logicalCpuCount": os.cpu_count(),
            "cpu": platform.processor(), "python": sys.version, "physicalMemoryBytes": None,
            "availableMemoryBytes": None, "memoryLimitAppliedByRunner": False}
    if os.name == "nt":
        class MemoryStatus(ctypes.Structure):
            _fields_ = [("length", ctypes.c_ulong), ("load", ctypes.c_ulong)] + [
                (name, ctypes.c_ulonglong) for name in ("totalPhys", "availPhys", "totalPage", "availPage", "totalVirtual", "availVirtual", "availExtended")]
        memory = MemoryStatus(); memory.length = ctypes.sizeof(memory)
        if ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(memory)):
            info.update(physicalMemoryBytes=memory.totalPhys, availableMemoryBytes=memory.availPhys)
        try:
            import winreg
            with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, r"HARDWARE\DESCRIPTION\System\CentralProcessor\0") as key:
                info["cpu"] = winreg.QueryValueEx(key, "ProcessorNameString")[0].strip()
        except OSError:
            pass
    elif hasattr(os, "sysconf"):
        try:
            info["physicalMemoryBytes"] = os.sysconf("SC_PAGE_SIZE") * os.sysconf("SC_PHYS_PAGES")
            info["availableMemoryBytes"] = os.sysconf("SC_PAGE_SIZE") * os.sysconf("SC_AVPHYS_PAGES")
        except (OSError, ValueError):
            pass
    return info


def source_metadata(repo, output):
    def git(*args):
        result = subprocess.run(["git", "-C", str(repo), *args], capture_output=True, check=False)
        if result.returncode:
            raise RunError("Cannot capture Git state: " + result.stderr.decode("utf-8", errors="replace"))
        return result.stdout
    status = git("status", "--porcelain=v1", "--untracked-files=all")
    patch = git("diff", "HEAD", "--binary", "--no-ext-diff")
    (output / "git-status.txt").write_bytes(status)
    (output / "git-diff.patch").write_bytes(patch)
    paths = git("ls-files", "--cached", "--others", "--exclude-standard", "-z").split(b"\0")
    files, tree = [], hashlib.sha256()
    for raw in sorted(set(paths)):
        if not raw:
            continue
        relative = os.fsdecode(raw)
        path = repo / relative
        if path.is_file():
            # Output directories should be ignored; exclude this run even if a
            # caller intentionally places it in a non-ignored directory.
            if path.resolve().is_relative_to(output):
                continue
            digest = sha256(path)
            files.append({"path": relative, "sha256": digest, "size": path.stat().st_size})
            tree.update(raw + b"\0" + digest.encode("ascii") + b"\n")
        else:
            tree.update(raw + b"\0MISSING\n")
    write_json(output / "source-files.json", files)
    return {"head": git("rev-parse", "HEAD").decode().strip(), "statusSha256": hashlib.sha256(status).hexdigest(),
            "diffSha256": hashlib.sha256(patch).hexdigest(), "workingTreeContentSha256": tree.hexdigest(),
            "dirty": bool(status), "repo": str(repo)}


def runtime_identity(source, executables):
    """Build a deterministic source/runtime pairing manifest.

    The identity is an attestation of the exact source and runtime bytes that
    the runner observed together. It does not claim that an incremental build
    causally rebuilt every object; callers that need that guarantee must use a
    clean build (or another build-system attestation) before recording it.
    """
    source_sha = source.get("workingTreeContentSha256") if isinstance(source, dict) else None
    if not isinstance(source_sha, str) or not re.fullmatch(r"[a-f0-9]{64}", source_sha):
        return None
    entries = {}
    for kind, metadata in sorted((executables or {}).items()):
        if not isinstance(metadata, dict):
            return None
        digest = metadata.get("sha256")
        size = metadata.get("size")
        path = metadata.get("path")
        if (not isinstance(digest, str) or not re.fullmatch(r"[a-f0-9]{64}", digest)
                or not isinstance(size, int) or isinstance(size, bool) or size <= 0
                or not isinstance(path, str) or not path):
            return None
        adjacent = metadata.get("adjacentRuntimeFiles", [])
        if not isinstance(adjacent, list):
            return None
        runtime = []
        for item in adjacent:
            if (not isinstance(item, dict) or not isinstance(item.get("name"), str)
                    or not re.fullmatch(r"[a-f0-9]{64}", str(item.get("sha256", "")))
                    or not isinstance(item.get("size"), int) or isinstance(item.get("size"), bool)
                    or item["size"] <= 0):
                return None
            runtime.append({"name": item["name"], "size": item["size"], "sha256": item["sha256"]})
        runtime.sort(key=lambda item: item["name"])
        entries[kind] = {
            "path": path, "name": Path(path).name, "size": size, "sha256": digest,
            "configurationFromDirectory": metadata.get("configurationFromDirectory", "unknown"),
            "adjacentRuntimeFiles": runtime,
            "cmakeCacheSha256": metadata.get("cmakeCacheSha256"),
        }
    payload = {"schema": 1, "sourceWorkingTreeContentSha256": source_sha,
               "executables": entries,
               "causalBuildVerified": False,
               "note": "Observed source/runtime pairing; use a clean build or build-system attestation for causal provenance."}
    encoded = json.dumps(payload, sort_keys=True, separators=(",", ":"), ensure_ascii=False, allow_nan=False).encode("utf-8")
    payload["identitySha256"] = hashlib.sha256(encoded).hexdigest()
    return payload


def validate_runtime_identity(manifest, source, executables):
    """Fail closed when an identity manifest does not match observed inputs."""
    if not isinstance(manifest, dict) or manifest.get("schema") != 1:
        raise RunError("Unsupported runtime identity manifest")
    expected = runtime_identity(source, executables)
    if expected is None:
        raise RunError("Cannot construct runtime identity from source/executable metadata")
    supplied = dict(manifest)
    identity = supplied.pop("identitySha256", None)
    if identity != expected.get("identitySha256"):
        raise RunError("Runtime identity hash mismatch")
    if supplied != {key: value for key, value in expected.items() if key != "identitySha256"}:
        raise RunError("Runtime identity contents mismatch")
    return True


def executable_metadata(path):
    path = Path(path).resolve(strict=True)
    configuration = next((p.name for p in path.parents if p.name in ("Debug", "Release", "RelWithDebInfo", "MinSizeRel")), "unknown")
    values = {"path": str(path), "sha256": sha256(path), "size": path.stat().st_size,
              "configurationFromDirectory": configuration}
    values["adjacentRuntimeFiles"] = [
        {"name": item.name, "size": item.stat().st_size, "sha256": sha256(item)}
        for item in sorted(path.parent.iterdir())
        if item.is_file() and (item.suffix.lower() == ".dll" or item.name == "JanusAiWorker.exe")]
    for parent in path.parents:
        cache = parent / "CMakeCache.txt"
        if cache.is_file():
            kept = {}
            for line in cache.read_text(encoding="utf-8", errors="replace").splitlines():
                if re.match(r"(?:CMAKE_(?:BUILD_TYPE|CONFIGURATION_TYPES|CXX_COMPILER|CXX_FLAGS(?:_[A-Z]+)?|GENERATOR)|JANUS_[A-Z_]+|Qt6_DIR):", line) and "=" in line:
                    key, value = line.split("=", 1); kept[key] = value
            values.update(cmakeCacheSha256=sha256(cache), cmakeSettings=kept)
            break
    return values


def summarize(samples):
    if not samples or any(not numeric(sample) for sample in samples):
        raise RunError("Cannot summarize missing/invalid samples")
    ordered = sorted(samples)
    return {"count": len(ordered), "minMs": ordered[0], "medianMs": ordered[(len(ordered) - 1) // 2],
            "p95Ms": ordered[math.ceil(len(ordered) * .95) - 1] if len(ordered) >= 50 else None,
            "maxMs": ordered[-1]}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--exe", type=Path, required=True, help="tPerfBenchmark executable")
    parser.add_argument("--fixtures", type=Path, required=True)
    parser.add_argument("--photo-input", type=Path, help="JPEG photograph for preparation; default 3rdparty/ai-assets/samples/portrait-pexels-5965592.jpg")
    parser.add_argument("--output", type=Path, required=True, help="New directory, never overwritten")
    parser.add_argument("--prepare", action="store_true", help="Prepare fixtures before measurement")
    parser.add_argument("--prepare-only", action="store_true")
    parser.add_argument("--scene", action="append", default=[], help="Core scene glob; repeat; defaults to all")
    parser.add_argument("--skip-core", action="store_true", help="Run only requested GUI/AI suites")
    parser.add_argument("--samples", type=int, default=50)
    parser.add_argument("--timeout", type=int, default=900, help="Maximum seconds per fresh process")
    parser.add_argument("--trace", choices=("on", "off"), default="on")
    parser.add_argument("--timeline-compression", choices=("plain", "gzip"), default="gzip",
                        help="Per-process timeline export; gzip keeps full test traces inside the 64 MiB budget")
    parser.add_argument("--ui-exe", type=Path)
    parser.add_argument("--ui-scene", action="append", choices=("startup", "navigation", "burst", "browse-1000", "browse-10000", "pyramid", "compare", "dual-page", "slideshow", "slideshow-navigation-fast", "slideshow-navigation-dwell", "smoke"))
    parser.add_argument("--allow-offscreen", action="store_true")
    parser.add_argument("--tiff-exe", type=Path)
    parser.add_argument("--tiff-scene", action="append", choices=tuple(f"tile{tile}-{overview}" for tile in (256, 512, 1024) for overview in ("overview", "no-overview")))
    parser.add_argument("--tiff-full-matrix", action="store_true", help="Prepare/run all 3 tile sizes; otherwise tile512 only")
    parser.add_argument("--ai-exe", type=Path)
    parser.add_argument("--ai-assets", type=Path)
    parser.add_argument("--ai-model-root", type=Path)
    parser.add_argument("--ai-image", type=Path)
    parser.add_argument("--ai-scene", action="append", choices=("portrait", "general", "upscale2", "upscale4", "inpaint"))
    parser.add_argument("--ai-repeats", type=int, default=3,
                        help="Fresh processes per AI scene (default 3); use 1 only within an interleaved repeated protocol")
    args = parser.parse_args(argv)
    output = args.output.resolve()
    if output.exists():
        parser.error("--output must be a new directory")
    output.mkdir(parents=True)
    diagnostic_only = any(os.environ.get(key) == "1" for key in (
        "JANUS_PERF_COMPARE_PAINT_DIAGNOSTICS", "JANUS_PERF_COMPARE_QT_PRIVATE_DIAGNOSTICS", "JANUS_PERF_INPAINT_ORT_OPTIMIZERS",
        "JANUS_PERF_WORKER_STARTUP_DIAGNOSTICS"))
    run = {"schema": 1, "startedAt": utc_now(), "complete": False, "results": [], "traceEnabled": args.trace == "on",
           "timelineCompression": args.timeline_compression,
           "cacheSemantics": "Application caches controlled per scene; OS cache uncontrolled, never disk-cold.",
           "performanceValid": not args.allow_offscreen and not diagnostic_only,
           "diagnosticOnly": diagnostic_only}
    try:
        if not 1 <= args.samples <= 1000 or args.timeout <= 0 or not 1 <= args.ai_repeats <= 100:
            raise RunError("samples must be 1..1000, AI repeats 1..100, and timeout must be positive")
        if (args.ai_scene or args.ai_assets or args.ai_model_root or args.ai_image) and not args.ai_exe:
            raise RunError("AI arguments require --ai-exe")
        if args.ui_scene and not args.ui_exe:
            raise RunError("--ui-scene requires --ui-exe")
        if (args.tiff_scene or args.tiff_full_matrix) and not args.tiff_exe:
            raise RunError("TIFF arguments require --tiff-exe")
        repo = Path(__file__).resolve().parent.parent
        run.update(machine=machine_metadata(), source=source_metadata(repo, output),
                   freeOutputDiskBytes=shutil.disk_usage(output).free,
                   environment={**{key: os.environ[key] for key in ("QT_QPA_PLATFORM", "QT_PLUGIN_PATH", "QT_IMAGEIO_MAXALLOC", "OMP_NUM_THREADS", "OMP_THREAD_LIMIT", "QT_SCREEN_SCALE_FACTORS", "QT_SCALE_FACTOR", "JANUS_PERF_INPAINT_SESSION_PROFILE", "JANUS_PERF_COMPARE_PAINT_DIAGNOSTICS", "JANUS_PERF_COMPARE_QT_PRIVATE_DIAGNOSTICS", "JANUS_PERF_INPAINT_ORT_OPTIMIZERS", "JANUS_PERF_WORKER_STARTUP_DIAGNOSTICS") if key in os.environ},
                                "JANUS_PERF_COMPRESS_TIMELINE": "1" if args.timeline_compression == "gzip" else "0"})
        run["aiRepeatsPerScene"] = args.ai_repeats
        if "JANUS_EXPERIMENTAL_FOREGROUND_LANE" in os.environ:
            run["environment"]["JANUS_EXPERIMENTAL_FOREGROUND_LANE"] = os.environ["JANUS_EXPERIMENTAL_FOREGROUND_LANE"]
        binaries = {"core": args.exe.resolve(strict=True)}
        if args.ui_exe: binaries["ui"] = args.ui_exe.resolve(strict=True)
        if args.ai_exe: binaries["ai"] = args.ai_exe.resolve(strict=True)
        if args.tiff_exe: binaries["tiff"] = args.tiff_exe.resolve(strict=True)
        run["executables"] = {kind: executable_metadata(path) for kind, path in binaries.items()}
        identity = runtime_identity(run["source"], run["executables"])
        if identity is not None:
            write_json(output / "runtime-identity.json", identity)
            run["runtimeIdentity"] = {"file": "runtime-identity.json",
                                       "identitySha256": identity["identitySha256"],
                                       "causalBuildVerified": identity["causalBuildVerified"]}
        env = dict(os.environ)
        env["JANUS_PERF_DISABLE"] = "0" if args.trace == "on" else "1"
        env["JANUS_PERF_MODE"] = "test"
        env["JANUS_PERF_SAMPLE_MS"] = "10"
        env["JANUS_PERF_COMPRESS_TIMELINE"] = run["environment"]["JANUS_PERF_COMPRESS_TIMELINE"]
        env.pop("JANUS_PERF_PARENT_ID", None)
        env.pop("JANUS_PERF_DIR", None)
        fixtures = args.fixtures.resolve()
        if args.prepare or args.prepare_only:
            photo = (args.photo_input or repo / "3rdparty" / "ai-assets" / "samples" / "portrait-pexels-5965592.jpg").resolve()
            if not photo.is_file():
                raise RunError("Photograph missing; provide an existing --photo-input for fixture preparation")
            run["photoInput"] = {"path": str(photo), "size": photo.stat().st_size, "sha256": sha256(photo)}
            run_process([binaries["core"], "--prepare-fixtures", fixtures, "--photo-source", photo], output / "prepare-core.log", env, args.timeout)
            if args.ui_exe:
                run_process([binaries["ui"], "--prepare-ui-fixtures", fixtures], output / "prepare-ui.log", env, args.timeout)
            if args.tiff_exe:
                command = [binaries["tiff"], "--prepare-fixtures", fixtures]
                if args.tiff_full_matrix: command.append("--full-matrix")
                run_process(command, output / "prepare-tiff.log", env, args.timeout)
        run["fixtures"] = {"core": validate_manifest(fixtures, expected_count=69)}
        env["JANUS_BENCH_MANIFEST_SHA256"] = run["fixtures"]["core"]["sha256"]
        if args.ui_exe:
            run["fixtures"]["ui"] = validate_manifest(fixtures, "gui-fixture-manifest.json", 11001)
        if args.tiff_exe:
            run["fixtures"]["tiff"] = validate_manifest(fixtures, "tiff-fixture-manifest.json")
        if args.ai_exe:
            if not args.ai_model_root:
                raise RunError("AI benchmarks require --ai-model-root")
            args.ai_model_root = args.ai_model_root.resolve()
            if args.ai_assets:
                run_process([binaries["ai"], "--prepare", args.ai_assets.resolve(strict=True), args.ai_model_root], output / "prepare-ai.log", env, args.timeout)
            if not args.prepare_only:
                if not args.ai_image:
                    raise RunError("AI benchmarks require --ai-image")
                args.ai_image = args.ai_image.resolve(strict=True)
                run["aiInput"] = {"path": str(args.ai_image), "size": args.ai_image.stat().st_size, "sha256": sha256(args.ai_image)}
        jobs = []
        if not args.prepare_only:
            if not args.skip_core:
                listed = subprocess.run([str(binaries["core"]), "--list-scenes"], capture_output=True, env=env, timeout=30, check=True)
                available = json.loads(listed.stdout)
                if not isinstance(available, list) or not available or any(not isinstance(s, str) for s in available):
                    raise RunError("Executable returned no scene inventory")
                for pattern in args.scene:
                    if not any(fnmatch.fnmatchcase(scene, pattern) for scene in available):
                        raise RunError(f"No core scene matches {pattern!r}")
                selected = [scene for scene in available if not args.scene or any(fnmatch.fnmatchcase(scene, p) for p in args.scene)]
                jobs.extend(("core", scene, 1) for scene in selected)
            if args.ui_exe:
                jobs.extend(("ui", scene, attempt)
                            for scene in (args.ui_scene or ("startup", "navigation", "burst", "browse-1000", "browse-10000", "pyramid", "compare", "dual-page", "slideshow"))
                            for attempt in range(1, 51 if scene == "startup" else 2))
            if args.ai_exe:
                jobs.extend(("ai", scene, attempt) for scene in (args.ai_scene or ("portrait", "upscale2", "upscale4", "inpaint")) for attempt in range(1, args.ai_repeats + 1))
            if args.tiff_exe:
                jobs.extend(("tiff", scene, 1) for scene in (args.tiff_scene or [f"tile{tile}-{overview}" for tile in ((256, 512, 1024) if args.tiff_full_matrix else (512,)) for overview in ("overview", "no-overview")]))
            if not jobs:
                raise RunError("No requested benchmark jobs")
        write_json(output / "run-metadata.json", run)
        csv_rows = []
        for index, (kind, scene, attempt) in enumerate(jobs, 1):
            safe = re.sub(r"[^A-Za-z0-9_.-]", "_", scene)
            directory = output / f"{index:03}-{kind}-{safe}-{attempt}"
            directory.mkdir()
            if kind == "core":
                command = [binaries[kind], "--fixtures", fixtures, "--scene", scene, "--output", directory, "--samples", args.samples]
            elif kind == "ui":
                command = [binaries[kind], "--fixtures", fixtures, "--scenario", scene, "--output", directory]
                if args.allow_offscreen: command.append("--allow-offscreen")
            elif kind == "tiff":
                command = [binaries[kind], "--fixtures", fixtures, "--scene", scene, "--output", directory]
            else:
                command = [binaries[kind], "--run", scene, args.ai_model_root, args.ai_image, directory]
            print(f"[{index}/{len(jobs)}] {kind}: {scene} #{attempt}", flush=True)
            job = {"kind": kind, "scene": scene, "attempt": attempt, "directory": str(directory), "complete": False}
            run["results"].append(job)
            write_json(output / "run-metadata.json", run)
            job_env = dict(env)
            if kind == "ui" and scene == "startup" and args.trace == "on":
                job_env["JANUS_PERF_DIR"] = str(directory / "trace")
            job.update(run_process(command, directory / "process.log", job_env, args.timeout))
            report = read_json(directory / {"ui": "gui-result.json", "tiff": "tiff-result.json"}.get(kind, "result.json"))
            samples = validate_result(kind, scene, report, args.trace == "on", args.allow_offscreen)
            if (directory / "failure.json").exists():
                raise RunError(f"Scenario emitted failure.json: {directory}")
            if args.trace == "on": job["mergedTrace"] = merge_traces(directory, require_ai_worker=kind == "ai")
            if samples:
                job["summary"] = summarize(samples)
                csv_rows.extend({"kind": kind, "scene": scene, "attempt": attempt, "sample": i, "metric": "elapsed", "value": ms, "unit": "ms"} for i, ms in enumerate(samples))
            else:
                csv_rows.extend({"kind": kind, "scene": scene, "attempt": attempt, "sample": i, "metric": metric["name"], "value": metric["value"], "unit": metric.get("unit", "")} for i, metric in enumerate(report["measurements"]))
            job["complete"] = True
            # Scene-local settings/backend provenance stay linked and embedded.
            job["result"] = report
            write_json(directory / "metadata.json", {"machine": run["machine"], "source": run["source"], "executable": run["executables"][kind], "fixtures": run["fixtures"], "job": job})
            write_json(output / "run-metadata.json", run)
            with (output / "samples.csv").open("w", newline="", encoding="utf-8") as stream:
                writer = csv.DictWriter(stream, fieldnames=("kind", "scene", "attempt", "sample", "metric", "value", "unit"))
                writer.writeheader(); writer.writerows(csv_rows)
        # Combine only repetitions of the same operation. Three AI process
        # samples remain explicitly three, never a statistically strong P95.
        groups = {}
        for row in csv_rows:
            groups.setdefault((row["kind"], row["scene"], row["metric"], row["unit"]), []).append(row["value"])
        summaries = []
        for (kind, scene, metric, unit), values in groups.items():
            stats = summarize(values)
            summaries.append({"kind": kind, "scene": scene, "metric": metric, "unit": unit, "count": stats["count"],
                              "minimum": stats["minMs"], "p50": stats["medianMs"], "p95": stats["p95Ms"], "maximum": stats["maxMs"],
                              "rawSamples": values})
        write_json(output / "summary.json", {"schema": 1, "groups": summaries,
                   "percentileMethod": "nearest rank; P95 null for fewer than 50 samples; GUI metrics grouped by name and unit"})
        with (output / "summary.csv").open("w", newline="", encoding="utf-8") as stream:
            writer = csv.DictWriter(stream, fieldnames=("kind", "scene", "metric", "unit", "count", "minimum", "p50", "p95", "maximum"), extrasaction="ignore")
            writer.writeheader(); writer.writerows(summaries)
        run["complete"] = True
        run["preparedOnly"] = args.prepare_only
        run["finishedAt"] = utc_now()
        write_json(output / "run-metadata.json", run)
        print(f"Completed: {output / 'run-metadata.json'}")
        return 0
    except (RunError, OSError, ValueError, zlib.error, subprocess.SubprocessError) as error:
        run.update(error=str(error), finishedAt=utc_now())
        write_json(output / "run-metadata.json", run)
        print(f"PERFORMANCE RUN FAILED: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
