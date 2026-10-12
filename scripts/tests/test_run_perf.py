"""Runner contracts; no Qt build, image codec, or AI download required."""
import hashlib
import base64
import gzip
import zlib
import importlib.util
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest import mock

SPEC = importlib.util.spec_from_file_location("run_perf", Path(__file__).parents[1] / "run-perf.py")
perf = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(perf)


class PerfRunnerTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)

    def tearDown(self):
        self.temp.cleanup()

    def manifest(self, **changes):
        data = b"encoded fixture bytes"
        (self.root / "image.png").write_bytes(data)
        entry = dict(path="image.png", size=len(data), sha256=hashlib.sha256(data).hexdigest(), width=2, height=3, channelBits=16)
        entry.update(changes)
        perf.write_json(self.root / "fixture-manifest.json", dict(schema=1, generator="janus-perf-v2", entries=[entry]))

    def test_manifest_records_encoded_size_hash_depth(self):
        self.manifest()
        info = perf.validate_manifest(self.root, expected_count=1)
        self.assertEqual(info["fileCount"], 1)
        self.assertEqual(info["encodedBytes"], len(b"encoded fixture bytes"))
        self.assertEqual(len(info["sha256"]), 64)

    def test_tampered_fixture_fails(self):
        self.manifest()
        (self.root / "image.png").write_bytes(b"wrong")
        with self.assertRaises(perf.RunError): perf.validate_manifest(self.root)

    def test_missing_or_incomplete_manifest_fails(self):
        with self.assertRaises(perf.RunError): perf.validate_manifest(self.root)
        self.manifest()
        with self.assertRaises(perf.RunError): perf.validate_manifest(self.root, expected_count=68)

    def test_paths_cannot_traverse_or_alias(self):
        for path in ("../escape.png", "C:/escape.png", "/escape.png", "a//b.png", "a/./b.png", "a\\b.png"):
            with self.subTest(path=path):
                self.manifest(path=path)
                with self.assertRaises(perf.RunError): perf.validate_manifest(self.root)

    def test_depth_and_dimensions_required(self):
        for changes in ({"channelBits": 32}, {"width": 0}, {"size": -1}, {"sha256": "X" * 64}):
            with self.subTest(changes=changes):
                self.manifest(**changes)
                with self.assertRaises(perf.RunError): perf.validate_manifest(self.root)

    def test_nonzero_process_never_succeeds(self):
        with self.assertRaises(perf.RunError):
            perf.run_process([sys.executable, "-c", "import sys; print('deliberate failure'); sys.exit(7)"], self.root / "log.txt")
        self.assertIn("deliberate failure", (self.root / "log.txt").read_text())

    def test_process_timeout_is_failure_and_reaped(self):
        with self.assertRaises(perf.RunError):
            perf.run_process([sys.executable, "-c", "import time; time.sleep(10)"], self.root / "log.txt", timeout=.1)

    def test_empty_and_nan_samples_fail(self):
        for samples in ([], [{"elapsedMs": float("nan")}], [{"elapsedMs": -1}]):
            with self.subTest(samples=samples):
                report = dict(complete=True, scene="decode/test", samples=samples, sampleCount=len(samples), trace={"enabled": True})
                with self.assertRaises(perf.RunError): perf.validate_result("core", "decode/test", report, True)

    def test_nav_requires_fifty_and_trace_mode(self):
        report = dict(complete=True, scene="nav/test", samples=[{"elapsedMs": 1}] * 49, sampleCount=49, trace={"enabled": True})
        with self.assertRaises(perf.RunError): perf.validate_result("core", "nav/test", report, True)
        report.update(samples=[{"elapsedMs": 1}] * 50, sampleCount=50)
        self.assertEqual(len(perf.validate_result("core", "nav/test", report, True)), 50)
        with self.assertRaises(perf.RunError): perf.validate_result("core", "nav/test", report, False)

    def test_ai_requires_real_nonempty_hashed_output(self):
        report = dict(success=True, operation="portrait", milliseconds=5, output_width=512, output_height=768,
                      source_pixel_sha256="a" * 64, output_pixel_sha256="b" * 64, trace_complete=True, trace_error="")
        self.assertEqual(perf.validate_result("ai", "portrait", report, True), [5])
        report["output_width"] = 0
        with self.assertRaises(perf.RunError): perf.validate_result("ai", "portrait", report, True)

    def test_gui_offscreen_cannot_be_native_performance(self):
        report = dict(success=True, scenario="smoke", performanceValid=False, measurements=[dict(name="x", value=1)], traceEnabled=False)
        with self.assertRaises(perf.RunError): perf.validate_result("ui", "smoke", report, False)
        self.assertEqual(perf.validate_result("ui", "smoke", report, False, allow_offscreen=True), [])

    def test_gui_diagnostic_report_is_validated_but_not_native_performance(self):
        report = dict(success=True, scenario="compare", performanceValid=False,
                      diagnosticOnly=True, measurements=[dict(name="x", value=1)],
                      traceEnabled=False)
        self.assertEqual(perf.validate_result("ui", "compare", report, False), [])

    def trace(self, folder, pid, events, complete=True, clock="qpc_same_machine", role="test", parent="0", raw_events=None, schema=1):
        folder = self.root / "trace" / folder; folder.mkdir(parents=True)
        lines = [dict(kind="header", schema=schema, maxOutputBytes=65536, pid=pid, clock=clock, role=role, parentId=parent), *(raw_events or []), dict(kind="footer", complete=complete, overflow=False, droppedEvents="0")]
        (folder / "raw.ndjson").write_text("\n".join(json.dumps(line) for line in lines) + "\n")
        perf.write_json(folder / "trace.json", dict(traceEvents=events, janus=dict(complete=complete, overflow=False, droppedEvents="0")))

    def completion(self, folder, **changes):
        folder = self.root / "trace" / folder
        (folder / "summary.csv").write_text("category,name\nscope,test\n")
        receipt = dict(schema=1, complete=True, error="", overflow=False, droppedEvents="0",
                       rawBytes=(folder / "raw.ndjson").stat().st_size,
                       traceBytes=perf.timeline_path(folder / "raw.ndjson").stat().st_size,
                       summaryBytes=(folder / "summary.csv").stat().st_size)
        receipt.update(changes)
        perf.write_json(folder / "completion.json", receipt)
        return receipt

    def compress_timeline(self, folder, members=1):
        folder = self.root / "trace" / folder
        plain = folder / "trace.json"
        payload = plain.read_bytes()
        step = max(1, (len(payload) + members - 1) // members)
        packed = b"".join(gzip.compress(payload[offset:offset + step], mtime=0)
                          for offset in range(0, len(payload), step))
        path = folder / "trace.json.gz"
        path.write_bytes(packed)
        plain.unlink()
        raw = folder / "raw.ndjson"
        lines = raw.read_text().splitlines()
        header = json.loads(lines[0]); header["timelineCompression"] = "gzip-members"
        lines[0] = json.dumps(header)
        raw.write_text("\n".join(lines) + "\n")
        return path, payload

    def test_gzip_members_merge_with_plain_worker_and_physical_receipt_sizes(self):
        host_events = [dict(name="host.scope", pid=10, ts=1, args={"label": "x" * 4096})]
        self.trace("host", 10, host_events, schema=2, role="ai-benchmark",
                   raw_events=[dict(kind="scope", operationId="42")])
        packed, decoded = self.compress_timeline("host", members=3)
        receipt = self.completion("host")
        self.assertEqual(receipt["traceBytes"], packed.stat().st_size)
        self.assertLess(receipt["traceBytes"], len(decoded))
        self.trace("worker", 11, [dict(name="worker.scope", pid=11, ts=2)],
                   schema=2, role="ai-worker", parent="42")
        self.completion("worker")
        info = perf.merge_traces(self.root, require_ai_worker=True)
        self.assertTrue(info["complete"])
        self.assertEqual({item["traceFile"] for item in info["completionReceipts"]},
                         {"trace.json", "trace.json.gz"})
        self.assertEqual(Path(info["path"]).name, "merged-trace.json.gz")
        self.assertFalse((self.root / "merged-trace.json").exists())
        merged = perf.read_timeline(info["path"])
        self.assertEqual(merged["janus"], info)
        self.assertEqual(merged["displayTimeUnit"], "ms")
        events = merged["traceEvents"]
        self.assertEqual(events[0], host_events[0])
        self.assertEqual(len(events), 2)

    def test_gzip_corruption_truncation_and_trailing_member_fail_closed(self):
        self.trace("host", 10, [], schema=2)
        path, _ = self.compress_timeline("host", members=2)
        original = path.read_bytes()
        bad_crc = original[:-8] + bytes([original[-8] ^ 1]) + original[-7:]
        for payload in (b"not-gzip", original[:-1], original[:-8], bad_crc,
                        original + b"trailing", original + gzip.compress(b"", mtime=0)[:-1]):
            with self.subTest(payload_size=len(payload)):
                path.write_bytes(payload)
                self.completion("host")  # Correct physical size; decoding must reject it.
                with self.assertRaisesRegex(perf.RunError, "corrupt or truncated timeline"):
                    perf.merge_traces(self.root)

    def test_gzip_decoded_size_cap_includes_all_members(self):
        self.trace("host", 10, [dict(name="scope", pid=10, ts=1)], schema=2)
        path, decoded = self.compress_timeline("host", members=3)
        self.completion("host")
        with mock.patch.object(perf, "MAX_TIMELINE_JSON_BYTES", len(decoded)):
            self.assertTrue(perf.merge_traces(self.root)["complete"])
        with mock.patch.object(perf, "MAX_TIMELINE_JSON_BYTES", len(decoded) - 1):
            with self.assertRaisesRegex(perf.RunError, "decoded bytes"):
                perf.merge_traces(self.root)
        # A tiny physical file may expand far past the cap, even when its JSON
        # would otherwise be valid. Test a small cap without allocating 256 MiB.
        bomb = decoded + b" " * (128 * 1024)
        path.write_bytes(gzip.compress(bomb, mtime=0))
        self.completion("host")
        self.assertLess(path.stat().st_size, 1024)
        with mock.patch.object(perf, "MAX_TIMELINE_JSON_BYTES", 1024):
            with self.assertRaisesRegex(perf.RunError, "decoded bytes"):
                perf.merge_traces(self.root)

    def test_gzip_retains_receipt_budget_and_loss_checks(self):
        self.trace("host", 10, [], schema=2)
        path, _ = self.compress_timeline("host")
        for changes in (dict(traceBytes=path.stat().st_size + 1), dict(complete=False),
                        dict(overflow=True), dict(droppedEvents="1")):
            with self.subTest(changes=changes):
                self.completion("host", **changes)
                with self.assertRaises(perf.RunError):
                    perf.merge_traces(self.root)
        raw = path.with_name("raw.ndjson")
        lines = raw.read_text().splitlines()
        header = json.loads(lines[0]); header["maxOutputBytes"] = 1
        lines[0] = json.dumps(header)
        raw.write_text("\n".join(lines) + "\n")
        self.completion("host")
        with self.assertRaisesRegex(perf.RunError, "output budget"):
            perf.merge_traces(self.root)

    def test_timeline_filename_must_be_unambiguous_and_match_header(self):
        self.trace("host", 10, [], schema=2)
        path, decoded = self.compress_timeline("host")
        self.completion("host")
        path.with_name("trace.json").write_bytes(decoded)
        with self.assertRaisesRegex(perf.RunError, "exactly one"):
            perf.merge_traces(self.root)
        path.unlink()  # Header still declares gzip while only a plain file exists.
        with self.assertRaisesRegex(perf.RunError, "differs from raw header"):
            perf.merge_traces(self.root)

    def test_gzip_exported_loss_and_nonfinite_json_are_rejected(self):
        self.trace("host", 10, [], schema=2)
        path, _ = self.compress_timeline("host")
        for payload in (b'{"traceEvents":[],"janus":{"complete":true,"overflow":false,"droppedEvents":"1"}}',
                        b'{"traceEvents":[],"janus":{"complete":true},"invalid":NaN}'):
            with self.subTest(payload=payload):
                path.write_bytes(gzip.compress(payload, mtime=0))
                self.completion("host")
                with self.assertRaises(perf.RunError):
                    perf.merge_traces(self.root)

    def test_runner_timeline_option_overrides_environment_and_records_effective_value(self):
        exe = self.root / "benchmark.exe"; exe.write_bytes(b"test executable")
        photo = self.root / "photo.jpg"; photo.write_bytes(b"test fixture")
        for label, arguments, expected in (("default", [], "1"), ("plain", ["--timeline-compression", "plain"], "0"),
                                           ("gzip", ["--timeline-compression", "gzip"], "1")):
            with self.subTest(mode=label):
                output = self.root / label
                with (mock.patch.dict(perf.os.environ, {"JANUS_PERF_COMPRESS_TIMELINE": "0" if expected == "1" else "1"}),
                      mock.patch.object(perf, "source_metadata", return_value={}),
                      mock.patch.object(perf, "machine_metadata", return_value={}),
                      mock.patch.object(perf, "executable_metadata", return_value={}),
                      mock.patch.object(perf, "validate_manifest", return_value={"sha256": "a" * 64}),
                      mock.patch.object(perf, "run_process", return_value={}) as run,
                      mock.patch("builtins.print")):
                    result = perf.main(["--exe", str(exe), "--fixtures", str(self.root / "fixtures"),
                                        "--output", str(output), "--prepare-only", "--photo-input", str(photo), *arguments])
                self.assertEqual(result, 0)
                self.assertEqual(run.call_args.args[2]["JANUS_PERF_COMPRESS_TIMELINE"], expected)
                metadata = perf.read_json(output / "run-metadata.json")
                self.assertEqual(metadata["timelineCompression"], "gzip" if expected == "1" else "plain")
                self.assertEqual(metadata["environment"]["JANUS_PERF_COMPRESS_TIMELINE"], expected)

    def test_interleaved_ai_runs_record_single_repeat_and_effective_profile(self):
        exe = self.root / "benchmark.exe"; exe.write_bytes(b"test executable")
        photo = self.root / "photo.jpg"; photo.write_bytes(b"test fixture")
        output = self.root / "interleaved"
        environment = {"JANUS_PERF_INPAINT_SESSION_PROFILE": "basic",
                       "JANUS_PERF_COMPARE_PAINT_DIAGNOSTICS": "1",
                       "JANUS_PERF_INPAINT_ORT_OPTIMIZERS": "1"}
        with (mock.patch.dict(perf.os.environ, environment),
              mock.patch.object(perf, "source_metadata", return_value={}),
              mock.patch.object(perf, "machine_metadata", return_value={}),
              mock.patch.object(perf, "executable_metadata", return_value={}),
              mock.patch.object(perf, "validate_manifest", return_value={"sha256": "a" * 64}),
              mock.patch.object(perf, "run_process", return_value={}) as run,
              mock.patch.object(perf, "read_json", return_value={}),
              mock.patch.object(perf, "validate_result", return_value=[123.0]),
              mock.patch.object(perf, "merge_traces", return_value={}),
              mock.patch("builtins.print")):
            result = perf.main(["--exe", str(exe), "--fixtures", str(self.root / "fixtures"),
                                "--output", str(output), "--skip-core", "--ai-exe", str(exe),
                                "--ai-model-root", str(self.root), "--ai-image", str(photo),
                                "--ai-scene", "inpaint", "--ai-repeats", "1"])
        self.assertEqual(result, 0)
        self.assertEqual(run.call_count, 1)
        self.assertEqual(run.call_args.args[2]["JANUS_PERF_INPAINT_SESSION_PROFILE"], "basic")
        metadata = perf.read_json(output / "run-metadata.json")
        self.assertEqual(metadata["aiRepeatsPerScene"], 1)
        self.assertTrue(metadata["diagnosticOnly"])
        self.assertFalse(metadata["performanceValid"])
        self.assertEqual(len(metadata["results"]), 1)
        for key, value in environment.items():
            self.assertEqual(metadata["environment"][key], value)
        summary = perf.read_json(output / "summary.json")["groups"][0]
        self.assertEqual(summary["count"], 1)
        self.assertIsNone(summary["p95"])

    def test_each_observation_flag_excludes_performance_independently(self):
        exe = self.root / "flag-benchmark.exe"; exe.write_bytes(b"test executable")
        photo = self.root / "flag-photo.jpg"; photo.write_bytes(b"test fixture")
        keys = ("JANUS_PERF_COMPARE_PAINT_DIAGNOSTICS", "JANUS_PERF_COMPARE_QT_PRIVATE_DIAGNOSTICS",
                "JANUS_PERF_INPAINT_ORT_OPTIMIZERS", "JANUS_PERF_WORKER_STARTUP_DIAGNOSTICS")
        for index, key in enumerate(keys):
            for value in ("1", "0", "01", "+1", " 1 "):
                output = self.root / ("flag-" + str(index) + "-" + repr(value))
                env = dict.fromkeys(keys, "0"); env[key] = value
                with (self.subTest(key=key, value=value), mock.patch.dict(perf.os.environ, env),
                      mock.patch.object(perf, "source_metadata", return_value={}),
                      mock.patch.object(perf, "machine_metadata", return_value={}),
                      mock.patch.object(perf, "executable_metadata", return_value={}),
                      mock.patch.object(perf, "validate_manifest", return_value={"sha256": "a" * 64}),
                      mock.patch.object(perf, "run_process", return_value={}),
                      mock.patch("builtins.print")):
                    result = perf.main(["--exe", str(exe), "--fixtures", str(self.root / "fixtures"),
                                        "--output", str(output), "--prepare-only", "--photo-input", str(photo)])
                self.assertEqual(result, 0)
                metadata = perf.read_json(output / "run-metadata.json")
                self.assertEqual(metadata["diagnosticOnly"], value == "1")
                self.assertEqual(metadata["performanceValid"], value != "1")
                self.assertEqual(metadata["environment"][key], value)

    def test_invalid_ai_repeat_count_fails_before_measurement(self):
        for repeat in ("0", "101", "-1"):
            with self.subTest(repeat=repeat), mock.patch.object(perf, "run_process") as run, mock.patch("builtins.print"):
                result = perf.main(["--exe", "unused", "--fixtures", "unused",
                                    "--output", str(self.root / ("invalid-repeats-" + repeat)),
                                    "--ai-repeats", repeat])
                self.assertEqual(result, 1)
                run.assert_not_called()

    def test_schema2_requires_final_receipt_and_exact_three_file_sizes(self):
        self.trace("host", 10, [], schema=2)
        with self.assertRaises(perf.RunError): perf.merge_traces(self.root)
        self.completion("host")
        info = perf.merge_traces(self.root)
        self.assertEqual(len(info["completionReceipts"]), 1)
        self.assertTrue(info["complete"])
        (self.root / "trace" / "host" / "summary.csv").write_text("truncated")
        with self.assertRaises(perf.RunError): perf.merge_traces(self.root)

    def test_schema2_rejects_failed_receipt_even_when_raw_and_trace_say_complete(self):
        self.trace("host", 10, [], schema=2)
        for changes in (dict(complete=False), dict(error="trace_export_write_failed"), dict(overflow=True),
                        dict(droppedEvents="1"), dict(traceBytes=1), dict(summaryBytes=0), dict(droppedEvents=False)):
            with self.subTest(changes=changes):
                self.completion("host", **changes)
                with self.assertRaises(perf.RunError): perf.merge_traces(self.root)

    def test_schema2_rejects_receipt_or_combined_files_over_budget(self):
        self.trace("host", 10, [], schema=2)
        receipt = self.completion("host", padding="x" * 1024)
        with self.assertRaises(perf.RunError): perf.merge_traces(self.root)
        self.completion("host")
        folder = self.root / "trace" / "host"
        raw_path = folder / "raw.ndjson"
        lines = raw_path.read_text().splitlines()
        header = json.loads(lines[0]); header["maxOutputBytes"] = 1; lines[0] = json.dumps(header)
        raw_path.write_text("\n".join(lines) + "\n")
        self.completion("host")
        with self.assertRaises(perf.RunError): perf.merge_traces(self.root)

    def test_schema2_ai_child_requires_its_own_final_receipt(self):
        self.trace("host", 10, [], schema=2, role="ai-benchmark", raw_events=[dict(kind="scope", operationId="42")])
        self.completion("host")
        self.trace("worker", 11, [], schema=2, role="ai-worker", parent="42")
        with self.assertRaises(perf.RunError): perf.merge_traces(self.root, require_ai_worker=True)
        self.completion("worker", complete=False, error="trace_export_write_failed")
        with self.assertRaises(perf.RunError): perf.merge_traces(self.root, require_ai_worker=True)
        self.completion("worker")
        self.assertTrue(perf.merge_traces(self.root, require_ai_worker=True)["complete"])

    def test_merged_trace_keeps_pids_without_duplicate_child_samples(self):
        self.trace("host", 10, [dict(name="process", pid=10, ts=1), dict(name="process", pid=11, ts=1), dict(name="host.scope", pid=10, ts=2)])
        self.trace("worker-op/worker", 11, [dict(name="process", pid=11, ts=2), dict(name="worker.scope", pid=11, ts=3)])
        info = perf.merge_traces(self.root)
        merged = perf.read_json(self.root / "merged-trace.json")
        self.assertEqual(info["removedDuplicateChildSamples"], 1)
        self.assertEqual(len(merged["traceEvents"]), 4)
        self.assertEqual({event["pid"] for event in merged["traceEvents"]}, {10, 11})

    def test_missing_or_partial_trace_is_failure(self):
        with self.assertRaises(perf.RunError): perf.merge_traces(self.root)
        self.trace("bad", 10, [], complete=False)
        with self.assertRaises(perf.RunError): perf.merge_traces(self.root)

    def test_cross_process_clock_requires_qpc(self):
        self.trace("a", 1, [], clock="steady_clock")
        self.trace("b", 2, [], clock="steady_clock")
        with self.assertRaises(perf.RunError): perf.merge_traces(self.root)

    def test_ai_worker_sidecar_required_and_parent_linked(self):
        self.trace("host", 10, [], role="ai-benchmark", raw_events=[dict(kind="scope", operationId="42")])
        with self.assertRaises(perf.RunError): perf.merge_traces(self.root, require_ai_worker=True)
        self.trace("worker", 11, [], role="ai-worker", parent="43")
        with self.assertRaises(perf.RunError): perf.merge_traces(self.root, require_ai_worker=True)
        path = self.root / "trace" / "worker" / "raw.ndjson"
        lines = path.read_text().splitlines()
        header = json.loads(lines[0]); header["parentId"] = "42"; lines[0] = json.dumps(header)
        path.write_text("\n".join(lines) + "\n")
        self.assertTrue(perf.merge_traces(self.root, require_ai_worker=True)["complete"])

    def test_resource_peak_uses_real_group_batch_not_independent_peaks(self):
        def sample(pid, timestamp, private, user):
            return dict(kind="sample", pid=pid, creationTime100ns=str(pid), timestampNs=timestamp,
                        privateBytes=private, workingSetBytes=private + 5, lifetimePeakPrivateBytes=300,
                        lifetimePeakWorkingSetBytes=400, user100ns=user, kernel100ns=user * 2,
                        ioReadBytes=user, ioWriteBytes=user * 3, memoryAvailable=True, cpuAvailable=True, ioAvailable=True)
        host_samples = [sample(10, 1, 100, 10), sample(10, 2, 150, 20), sample(11, 1, 999, 0),
                        dict(kind="process_group", timestampNs=1, batch=1, processCount=2, available=True, privateSumBytes=220),
                        dict(kind="process_group", timestampNs=2, batch=2, processCount=2, available=True, privateSumBytes=210)]
        self.trace("host", 10, [], role="ai-benchmark", raw_events=host_samples)
        self.trace("worker", 11, [], role="ai-worker", raw_events=[sample(11, 1, 120, 30), sample(11, 2, 60, 50)])
        perf.merge_traces(self.root)
        report = perf.read_json(self.root / "resources.json")
        host, worker = report["processes"]
        self.assertEqual(host["sampledPeakPrivateBytes"], 150)
        self.assertEqual(worker["sampledPeakPrivateBytes"], 120)  # ignore host duplicate 999
        self.assertEqual(worker["user100nsDelta"], 20)
        self.assertEqual(worker["ioWriteBytesDelta"], 60)
        self.assertEqual(report["processGroups"][0]["sampledPeakPrivateSumBytes"], 220)  # not 150+120
        self.assertEqual(report["processGroups"][0]["peakBatch"], 1)

    def test_missing_resource_counter_is_unavailable_not_zero(self):
        self.trace("host", 10, [], raw_events=[dict(kind="sample", pid=10, timestampNs=1)])
        perf.merge_traces(self.root)
        row = perf.read_json(self.root / "resources.json")["processes"][0]
        self.assertIsNone(row["sampledPeakPrivateBytes"])
        self.assertIsNone(row["user100nsDelta"])
        self.assertEqual(row["memoryUnavailableSamples"], 1)

    def test_summary_preserves_sample_count_and_nearest_rank(self):
        self.assertEqual(perf.summarize(list(range(1, 51))), dict(count=50, minMs=1, medianMs=25, p95Ms=48, maxMs=50))
        with self.assertRaises(perf.RunError): perf.summarize([])
        self.assertIsNone(perf.summarize([1, 2, 3])["p95Ms"])

    def test_bounded_compressed_raw_batches(self):
        payload = b'{"kind":"counter","value":42}\n'
        packed = len(payload).to_bytes(4, "big") + zlib.compress(payload, 1)
        record = dict(kind="batch", codec="qcompress-zlib", data=base64.b64encode(packed).decode())
        path = self.root / "raw.ndjson"
        path.write_text(json.dumps(record) + "\n")
        self.assertEqual(list(perf.raw_records(path)), [dict(kind="counter", value=42)])
        for corrupt in ((65537).to_bytes(4, "big") + packed[4:], packed[:-1], packed + b"extra"):
            record["data"] = base64.b64encode(corrupt).decode()
            path.write_text(json.dumps(record) + "\n")
            with self.assertRaises(perf.RunError): list(perf.raw_records(path))

    def test_machine_metadata_does_not_claim_memory_limit(self):
        self.assertFalse(perf.machine_metadata()["memoryLimitAppliedByRunner"])

    def test_runtime_identity_is_deterministic_and_validates_pairing(self):
        source = {"workingTreeContentSha256": "a" * 64}
        executables = {"ui": {"path": str(self.root / "janus-ui.dll"), "size": 7,
                               "sha256": "b" * 64, "configurationFromDirectory": "Release",
                               "adjacentRuntimeFiles": [{"name": "Qt6Core.dll", "size": 9,
                                                          "sha256": "c" * 64}],
                               "cmakeCacheSha256": "d" * 64}}
        first = perf.runtime_identity(source, executables)
        second = perf.runtime_identity(source, executables)
        self.assertEqual(first, second)
        self.assertEqual(len(first["identitySha256"]), 64)
        self.assertTrue(perf.validate_runtime_identity(first, source, executables))

        tampered = dict(first)
        tampered["executables"] = dict(first["executables"])
        tampered["executables"]["ui"] = dict(first["executables"]["ui"])
        tampered["executables"]["ui"]["sha256"] = "e" * 64
        with self.assertRaisesRegex(perf.RunError, "identity contents mismatch"):
            perf.validate_runtime_identity(tampered, source, executables)

    def test_runtime_identity_is_unavailable_for_incomplete_metadata(self):
        self.assertIsNone(perf.runtime_identity({}, {}))
        self.assertIsNone(perf.runtime_identity({"workingTreeContentSha256": "a" * 64},
                                                 {"ui": {"path": "x", "size": 1,
                                                         "sha256": "bad", "adjacentRuntimeFiles": []}}))

    def test_prepare_run_writes_runtime_identity_manifest(self):
        exe = self.root / "benchmark.exe"; exe.write_bytes(b"test executable")
        photo = self.root / "photo.jpg"; photo.write_bytes(b"test fixture")
        source = {"workingTreeContentSha256": "a" * 64}
        executable = {"path": str(exe), "size": 7, "sha256": "b" * 64,
                      "configurationFromDirectory": "Release", "adjacentRuntimeFiles": [],
                      "cmakeCacheSha256": "c" * 64}
        output = self.root / "identity-run"
        with (mock.patch.object(perf, "source_metadata", return_value=source),
              mock.patch.object(perf, "machine_metadata", return_value={}),
              mock.patch.object(perf, "executable_metadata", return_value=executable),
              mock.patch.object(perf, "validate_manifest", return_value={"sha256": "d" * 64}),
              mock.patch.object(perf, "run_process", return_value={}),
              mock.patch("builtins.print")):
            self.assertEqual(perf.main(["--exe", str(exe), "--fixtures", str(self.root / "fixtures"),
                                        "--output", str(output), "--prepare-only", "--photo-input", str(photo)]), 0)
        manifest = perf.read_json(output / "runtime-identity.json")
        metadata = perf.read_json(output / "run-metadata.json")
        self.assertTrue(perf.validate_runtime_identity(manifest, source, {"core": executable}))
        self.assertEqual(metadata["runtimeIdentity"]["identitySha256"], manifest["identitySha256"])


if __name__ == "__main__":
    unittest.main()
