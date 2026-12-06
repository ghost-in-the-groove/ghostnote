# SPDX-License-Identifier: AGPL-3.0-or-later
"""Offline unit tests for scripts/callgrind_costs.py."""

from __future__ import annotations

import contextlib
import io
import json
from pathlib import Path
import tempfile
import unittest
from unittest import mock

import callgrind_costs


SAMPLE_CALLGRIND = """# callgrind format
version: 1
creator: callgrind-3.22.0
pid: 4242
cmd: ghostnote-cli import song.gp5
part: 1

positions: line
events: Ir
summary: 3000

ob=(1) /build/release/bin/ghostnote-cli
fl=(1) /src/cli/main.cpp
fn=(1) main
10 200
cfl=(2) /src/io/guitar_pro.cpp
cfn=(2) ghostnote::io::importGuitarPro(path)
calls=1 50
12 2500
cfl=(3) /src/core/song.cpp
cfn=(3) (anonymous namespace)::helper()
calls=2 80
15 300

fl=(2)
fn=(2)
50 1500
cfl=(3)
cfn=(3)
calls=5 80
55 1000

fl=(3)
fn=(3)
80 1200
* 100
totals: 3000
"""

MULTI_EVENT_CALLGRIND = """version: 1
positions: instr line
events: Dr Ir Dw
summary: 400 1250 90

ob=(1) /bin/cli
fl=(1) /src/a.cpp
fn=(1) alpha()
0x1000 10 50 750 10
cfl=(1)
cfn=(2) beta()
calls=1 0x2000 20
0x1010 11 20 500 5
fn=(2)
0x2000 20 20 500 5
"""


class ParseCallgrindTest(unittest.TestCase):
    def test_parses_compressed_names_self_and_inclusive_counts(self) -> None:
        profile = callgrind_costs.parse_callgrind(SAMPLE_CALLGRIND)
        self.assertEqual(profile.total_ir, 3000)
        self.assertEqual(profile.functions["main"].self_ir, 200)
        self.assertEqual(profile.functions["main"].inclusive_ir, 3000)
        self.assertEqual(profile.functions["ghostnote::io::importGuitarPro(path)"].self_ir, 1500)
        self.assertEqual(profile.functions["ghostnote::io::importGuitarPro(path)"].inclusive_ir, 2500)
        self.assertEqual(profile.functions["(anonymous namespace)::helper()"].self_ir, 1300)
        self.assertEqual(profile.functions["(anonymous namespace)::helper()"].inclusive_ir, 1300)
        self.assertEqual(sum(f.self_ir for f in profile.functions.values()), profile.total_ir)

    def test_parses_multi_position_and_multi_event_ir_column(self) -> None:
        profile = callgrind_costs.parse_callgrind(MULTI_EVENT_CALLGRIND)
        self.assertEqual(profile.total_ir, 1250)
        self.assertEqual(profile.functions["alpha()"].self_ir, 750)
        self.assertEqual(profile.functions["alpha()"].inclusive_ir, 1250)
        self.assertEqual(profile.functions["beta()"].self_ir, 500)
        self.assertEqual(profile.functions["beta()"].inclusive_ir, 500)

    def test_rejects_empty_or_missing_ir_event(self) -> None:
        with self.assertRaises(ValueError):
            callgrind_costs.parse_callgrind("")
        with self.assertRaises(ValueError):
            callgrind_costs.parse_callgrind("events: Dr Dw\nsummary: 10 20\n")


class RepeatabilityTest(unittest.TestCase):
    def test_identical_or_low_drift_repeats(self) -> None:
        p1 = callgrind_costs.parse_callgrind(SAMPLE_CALLGRIND)
        p2 = callgrind_costs.CallgrindProfile(total_ir=3005, functions=p1.functions)
        m = callgrind_costs.evaluate_repeatability("import-gp5", [p1, p2], repeat_threshold_percent=0.5)
        self.assertTrue(m.repeating)
        self.assertEqual(m.instructions, 3002)
        self.assertLess(m.drift_percent, 0.5)

    def test_noisy_drift_flags_unstable(self) -> None:
        p1 = callgrind_costs.CallgrindProfile(
            total_ir=10000,
            functions={"f": callgrind_costs.FunctionCost(10000, 10000)},
        )
        p2 = callgrind_costs.CallgrindProfile(
            total_ir=10500,
            functions={"f": callgrind_costs.FunctionCost(10500, 10500)},
        )
        m = callgrind_costs.evaluate_repeatability("render-audio-synth", [p1, p2], repeat_threshold_percent=0.5)
        self.assertFalse(m.repeating)
        self.assertAlmostEqual(m.drift_percent, 5.0, places=3)


class BaselineComparisonTest(unittest.TestCase):
    def _measurement(self, name: str, total: int, top: dict[str, dict[str, int]]) -> callgrind_costs.WorkloadMeasurement:
        return callgrind_costs.WorkloadMeasurement(
            name=name,
            runs_ir=[total],
            instructions=total,
            drift_percent=0.0,
            repeating=True,
            top_functions=top,
        )

    def test_within_margin_passes(self) -> None:
        baseline = {
            "margin_percent": 2.0,
            "workloads": {
                "import-gp5": {
                    "instructions": 10000,
                    "top_functions": {"hot()": {"self": 8000, "inclusive": 9000}},
                }
            },
        }
        m = self._measurement("import-gp5", 10150, {"hot()": {"self": 8150, "inclusive": 9150}})
        ok, lines = callgrind_costs.compare_with_baseline([m], baseline)
        self.assertTrue(ok)
        self.assertTrue(lines[0].startswith("OK"))

    def test_rise_beyond_margin_fails_and_blames_top_risers(self) -> None:
        baseline = {
            "margin_percent": 2.0,
            "workloads": {
                "sequence": {
                    "instructions": 10000,
                    "top_functions": {
                        "stable()": {"self": 5000, "inclusive": 5000},
                        "slowdown()": {"self": 2000, "inclusive": 3000},
                    },
                }
            },
        }
        m = self._measurement(
            "sequence",
            12500,
            {
                "stable()": {"self": 5000, "inclusive": 5000},
                "slowdown()": {"self": 4000, "inclusive": 5000},
                "new_helper()": {"self": 500, "inclusive": 500},
            },
        )
        ok, lines = callgrind_costs.compare_with_baseline([m], baseline)
        self.assertFalse(ok)
        joined = "\n".join(lines)
        self.assertIn("FAIL sequence", joined)
        self.assertIn("slowdown()", joined)
        self.assertIn("new_helper()", joined)
        self.assertIn("[new]", joined)
        self.assertNotIn("stable()", joined)

    def test_missing_or_extra_workloads_fail(self) -> None:
        baseline = {"margin_percent": 2.0, "workloads": {"old-one": {"instructions": 100, "top_functions": {}}}}
        m = self._measurement("new-one", 100, {})
        ok, lines = callgrind_costs.compare_with_baseline([m], baseline)
        self.assertFalse(ok)
        joined = "\n".join(lines)
        self.assertIn("new-one", joined)
        self.assertIn("old-one", joined)


class RecordAndCliModeTest(unittest.TestCase):
    def test_record_writes_valid_json_matching_schema(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            build_dir = tmp_path / "build"
            (build_dir / "bin").mkdir(parents=True)
            cli_path = build_dir / "bin" / "ghostnote-cli"
            cli_path.write_text("#!/bin/sh\n", encoding="utf-8")
            baseline_path = tmp_path / "instruction_counts.json"
            baseline_path.write_text('{"margin_percent": 2.0, "workloads": {}}\n', encoding="utf-8")

            profile_a = callgrind_costs.parse_callgrind(SAMPLE_CALLGRIND)
            profile_b = callgrind_costs.CallgrindProfile(
                total_ir=9000,
                functions={"renderFn()": callgrind_costs.FunctionCost(4000, 9000)},
            )
            fake_workloads = [
                callgrind_costs.Workload("import-gp5", ["import", "a.gp5"]),
                callgrind_costs.Workload("render-svg", ["render", "a.ghost"]),
            ]

            def fake_run(_cli: Path, workload: callgrind_costs.Workload, _cg_out: Path, **_kw):
                return profile_a if workload.name == "import-gp5" else profile_b

            stdout = io.StringIO()
            with (
                mock.patch("shutil.which", return_value="/usr/bin/valgrind"),
                mock.patch.object(callgrind_costs, "has_setarch_no_aslr", return_value=False),
                mock.patch.object(callgrind_costs, "resolve_soundfont", return_value=None),
                mock.patch.object(callgrind_costs, "prepare_workloads", return_value=fake_workloads),
                mock.patch.object(callgrind_costs, "run_callgrind_workload", side_effect=fake_run),
                contextlib.redirect_stdout(stdout),
            ):
                rc = callgrind_costs.main(["--build", str(build_dir), "--baseline", str(baseline_path), "--record"])

            self.assertEqual(rc, 0)
            recorded = json.loads(baseline_path.read_text(encoding="utf-8"))
            self.assertEqual(recorded["margin_percent"], 2.0)
            self.assertEqual(recorded["repeat_threshold_percent"], 0.5)
            self.assertEqual(set(recorded["workloads"]), {"import-gp5", "render-svg"})
            self.assertEqual(recorded["workloads"]["import-gp5"]["instructions"], 3000)
            self.assertEqual(recorded["workloads"]["import-gp5"]["repeat_drift_percent"], 0.0)
            self.assertIn("main", recorded["workloads"]["import-gp5"]["top_functions"])
            self.assertIn("--- BEGIN CALLGRIND BASELINE JSON ---", stdout.getvalue())

    def test_empty_baseline_without_record_prints_json_and_fails(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            build_dir = tmp_path / "build"
            (build_dir / "bin").mkdir(parents=True)
            (build_dir / "bin" / "ghostnote-cli").write_text("#!/bin/sh\n", encoding="utf-8")
            baseline_path = tmp_path / "instruction_counts.json"
            original = '{"margin_percent": 2.0, "repeat_threshold_percent": 0.5, "workloads": {}}\n'
            baseline_path.write_text(original, encoding="utf-8")

            profile_a = callgrind_costs.parse_callgrind(SAMPLE_CALLGRIND)
            fake_workloads = [callgrind_costs.Workload("import-gp5", ["import", "a.gp5"])]

            stdout = io.StringIO()
            with (
                mock.patch("shutil.which", return_value="/usr/bin/valgrind"),
                mock.patch.object(callgrind_costs, "has_setarch_no_aslr", return_value=False),
                mock.patch.object(callgrind_costs, "resolve_soundfont", return_value=None),
                mock.patch.object(callgrind_costs, "prepare_workloads", return_value=fake_workloads),
                mock.patch.object(callgrind_costs, "run_callgrind_workload", return_value=profile_a),
                contextlib.redirect_stdout(stdout),
            ):
                rc = callgrind_costs.main(["--build", str(build_dir), "--baseline", str(baseline_path)])

            self.assertEqual(rc, 1)
            self.assertEqual(baseline_path.read_text(encoding="utf-8"), original)
            self.assertIn('"import-gp5"', stdout.getvalue())
            self.assertIn("has no recorded workloads", stdout.getvalue())

    def test_verify_repeatability_fails_on_drift(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            build_dir = tmp_path / "build"
            (build_dir / "bin").mkdir(parents=True)
            (build_dir / "bin" / "ghostnote-cli").write_text("#!/bin/sh\n", encoding="utf-8")
            baseline_path = tmp_path / "instruction_counts.json"
            baseline_path.write_text('{"margin_percent": 2.0, "workloads": {}}\n', encoding="utf-8")

            runs = [
                callgrind_costs.CallgrindProfile(10000, {"f": callgrind_costs.FunctionCost(10000, 10000)}),
                callgrind_costs.CallgrindProfile(10300, {"f": callgrind_costs.FunctionCost(10300, 10300)}),
            ]
            fake_workloads = [callgrind_costs.Workload("sequence", ["sequence", "a.ghost"])]

            stdout = io.StringIO()
            with (
                mock.patch("shutil.which", return_value="/usr/bin/valgrind"),
                mock.patch.object(callgrind_costs, "has_setarch_no_aslr", return_value=False),
                mock.patch.object(callgrind_costs, "resolve_soundfont", return_value=None),
                mock.patch.object(callgrind_costs, "prepare_workloads", return_value=fake_workloads),
                mock.patch.object(callgrind_costs, "run_callgrind_workload", side_effect=runs),
                contextlib.redirect_stdout(stdout),
            ):
                rc = callgrind_costs.main([
                    "--build", str(build_dir),
                    "--baseline", str(baseline_path),
                    "--verify-repeatability",
                ])

            self.assertEqual(rc, 1)
            self.assertIn("UNSTABLE", stdout.getvalue())
            self.assertIn("non-repeating workload(s): sequence", stdout.getvalue())


if __name__ == "__main__":
    unittest.main()
