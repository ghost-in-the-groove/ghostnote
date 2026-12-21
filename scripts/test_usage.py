# SPDX-License-Identifier: AGPL-3.0-or-later
"""Tests of scripts/usage.py's reading of what the app reports and of its
process counters, run by `ghostnote.py check`."""

from __future__ import annotations

import io
import json
import os
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path

import usage

HELD = """ui language: en
hold: 10 s
held: 5 s, 12 wake-ups, 0 frames
pages kept: 3
smoke-test: ok (3 pages, 3 painted, 1 layouts)
"""

KEYS = ("keys: 40 typed, 39 shown; to the frame: median 12.5 ms, 95th percentile 30.1 ms, "
        "worst 41.0 ms; to the layout: median 3.2 ms, 95th percentile 5.0 ms, worst 6.4 ms\n")

START = ("start: main 41.2 ms, application 120.5 ms, engine 160.0 ms, loaded 512.3 ms, "
         "first frame 690.4 ms (from the process)\n"
         "start: sound restored 830.1 ms (from the process)\n")

AUDIO_BLOCKS = ("audio-blocks: 3750 blocks @ 48000 Hz, 128 frames (budget 2666.7 us): "
                "median 142.3 us (5.3 %), 99th percentile 410.8 us (15.4 %), "
                "worst 980.2 us (36.8 %), 2 overruns\n")

GRAPHICS_BACKEND = "graphics-backend: Direct3D 11 (windows)\n"


def _mark(private: float, threads: int, handles: int) -> dict:
    return {"ws_mib": private + 10.0, "private_mib": private, "threads": threads,
            "handles": handles, "gdi": 40, "user": 30}


class AppLines(unittest.TestCase):
    def test_chat_checks_require_the_requested_stage(self) -> None:
        scenario = usage.Scenario("chat", ["app", "--chat-check", "turn"], hold=10)
        run = usage.Run(0, 10.1, 0.1, 80, 90, 0, 0, output=HELD)
        self.assertIsNotNone(usage._run_failure_reason(scenario, run))
        run.output += "chat: open, panel 23.5 ms, turn 0.0 ms\r\n"
        self.assertIsNotNone(usage._run_failure_reason(scenario, run))
        run.output = HELD + "chat: turn, panel 23.5 ms, turn 51.2 ms\r\n"
        self.assertIsNone(usage._run_failure_reason(scenario, run))
        self.assertEqual(usage.parse_chat(run.output),
                         {"mode": "turn", "panel_ms": 23.5, "turn_ms": 51.2})
        self.assertIsNone(usage.parse_chat("chat: turn, panel 23.5 ms"))

    def test_held_counts_become_rates_over_the_span_counted(self) -> None:
        self.assertEqual(usage.parse_held(HELD), {"wake_ups_per_s": 2.4, "frames_per_s": 0.0})

    def test_no_held_line_gives_nothing(self) -> None:
        self.assertIsNone(usage.parse_held("hold: 10 s\nsmoke-test: ok\n"))

    def test_typed_notes_give_their_spread_to_the_frame_and_to_the_layout(self) -> None:
        self.assertEqual(usage.parse_keys("hold: 1 s\n" + KEYS), {
            "typed": 40, "shown": 39,
            "frame_median_ms": 12.5, "frame_p95_ms": 30.1, "frame_worst_ms": 41.0,
            "layout_median_ms": 3.2, "layout_p95_ms": 5.0, "layout_worst_ms": 6.4})
        self.assertIsNone(usage.parse_keys(HELD))

    def test_no_note_shown_gives_no_times(self) -> None:
        none = {"typed": 40, "shown": 0,
                "frame_median_ms": None, "frame_p95_ms": None, "frame_worst_ms": None,
                "layout_median_ms": None, "layout_p95_ms": None, "layout_worst_ms": None}
        self.assertEqual(usage.parse_keys("keys: 40 typed, 0 shown\n"), none)
        # As the app's lines come through the pipe on Windows.
        self.assertEqual(usage.parse_keys("hold: 1 s\r\nkeys: 40 typed, 0 shown\r\n"), none)

    def test_a_mark_that_cannot_be_read_does_not_stop_the_reading(self) -> None:
        def on_mark(name: str) -> None:
            raise OSError(name)

        lines: list[str] = []
        hold_seen = threading.Event()
        ready: list[float] = []
        usage._reader(io.BytesIO(b"mark: start\nhold: 1 s\nheld: 1 s, 1 wake-ups, 0 frames\n"),
                      lines, hold_seen, ready, on_mark)
        self.assertEqual(len(lines), 3)
        self.assertTrue(hold_seen.is_set())


class Switches(unittest.TestCase):
    def test_switches_are_counted_thread_by_thread(self) -> None:
        # Thread 2 ended between the readings, thread 3 started: its switches
        # all fall in between, thread 2's last ones are not seen.
        self.assertEqual(usage.switches_between({1: 10, 2: 500}, {1: 15, 3: 4}), 9)

    def test_a_thread_id_used_again_counts_from_nothing(self) -> None:
        self.assertEqual(usage.switches_between({7: 900}, {7: 30}), 30)
        # Threads are told apart by id and the time they started.
        self.assertEqual(usage.switches_between({(7, 100): 900}, {(7, 200): 950}), 950)


class StartLines(unittest.TestCase):
    def test_each_moment_of_the_start_is_read_from_the_process(self) -> None:
        self.assertEqual(usage.parse_start("hold: 3 s\n" + START), {
            "from": "the process", "main_ms": 41.2, "application_ms": 120.5, "engine_ms": 160.0,
            "loaded_ms": 512.3, "first_frame_ms": 690.4, "sound_restored_ms": 830.1})

    def test_a_start_counted_from_main_says_so(self) -> None:
        self.assertEqual(usage.parse_start("start: main 0.0 ms, application 52.5 ms (from main)\n"),
                         {"from": "main", "main_ms": 0.0, "application_ms": 52.5})

    def test_no_start_line_gives_nothing(self) -> None:
        self.assertIsNone(usage.parse_start(HELD))


class AudioBlockLines(unittest.TestCase):
    def test_audio_blocks_line_is_parsed(self) -> None:
        parsed = usage.parse_audio_blocks("hold: 10 s\r\n" + AUDIO_BLOCKS.replace("\n", "\r\n"))
        self.assertEqual(parsed, {
            "count": 3750,
            "sample_rate_hz": 48000.0,
            "block_size": 128,
            "budget_us": 2666.7,
            "median_us": 142.3,
            "median_percent": 5.3,
            "p99_us": 410.8,
            "p99_percent": 15.4,
            "worst_us": 980.2,
            "worst_percent": 36.8,
            "overruns": 2,
        })

    def test_no_audio_blocks_line_gives_nothing(self) -> None:
        self.assertIsNone(usage.parse_audio_blocks(HELD))

    def test_scenarios_include_audio_blocks_only_when_present(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            with_audio = _fake_python(root / "with_audio.py", f"print({AUDIO_BLOCKS.strip()!r})\n")
            without_audio = _fake_python(root / "without_audio.py", "print('ok')\n")
            results = usage.run_scenarios([
                usage.Scenario("play", with_audio),
                usage.Scenario("idle", without_audio),
            ], runs=1, env={})
            self.assertEqual(results[0]["audio_blocks_count"], 3750)
            self.assertEqual(results[0]["audio_blocks_budget_us"], 2666.7)
            self.assertEqual(results[0]["audio_blocks_median_us"], 142.3)
            self.assertEqual(results[0]["audio_blocks_p99_us"], 410.8)
            self.assertEqual(results[0]["audio_blocks_worst_us"], 980.2)
            self.assertEqual(results[0]["audio_blocks_overruns"], 2)
            self.assertNotIn("audio_blocks_count", results[1])
            report = usage.markdown(results)
            self.assertIn("| Audio blocks | Device | Budget us | Blocks | Overruns |", report)
            self.assertIn("| play | 48000 Hz, 128 frames | 2666.7 | 3750 | 2 | "
                          "142.3, 410.8, 980.2 | 5.3 %, 15.4 %, 36.8 % |", report)


class GraphicsBackendLines(unittest.TestCase):
    def test_graphics_backend_line_is_parsed(self) -> None:
        self.assertEqual(
            usage.parse_graphics_backend("smoke-test: ok\r\n" + GRAPHICS_BACKEND.replace("\n", "\r\n")),
            {"api": "Direct3D 11", "platform": "windows", "label": "Direct3D 11 (windows)"},
        )
        self.assertEqual(
            usage.parse_graphics_backend("graphics-backend: Software (offscreen)\n"),
            {"api": "Software", "platform": "offscreen", "label": "Software (offscreen)"},
        )
        self.assertIsNone(usage.parse_graphics_backend(HELD))

    def test_scenarios_record_graphics_backend_in_runs_scenario_and_markdown(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            with_gpu = _fake_python(
                root / "with_gpu.py",
                "print('smoke-test: ok')\n"
                "print('graphics-backend: Direct3D 11 (windows)')\n",
            )
            with_sw = _fake_python(
                root / "with_sw.py",
                "print('smoke-test: ok')\n"
                "print('graphics-backend: Software (offscreen)')\n",
            )
            cli_only = _fake_python(root / "cli_only.py", "print('ok')\n")
            results = usage.run_scenarios([
                usage.Scenario("app-gpu", with_gpu),
                usage.Scenario("cli", cli_only),
            ], runs=1, env={})
            self.assertEqual(results[0]["graphics_backend"], "Direct3D 11 (windows)")
            self.assertEqual(results[0]["graphics_api"], "Direct3D 11")
            self.assertEqual(results[0]["graphics_platform"], "windows")
            self.assertEqual(results[0]["run_results"][0]["graphics_backend"],
                             "Direct3D 11 (windows)")
            self.assertNotIn("graphics_backend", results[1])
            self.assertNotIn("graphics_backend", results[1]["run_results"][0])

            report = usage.markdown(results)
            self.assertIn("Graphics backend: Direct3D 11 (windows)", report)
            self.assertNotIn("| Graphics | Backend | Platform |", report)

            mixed = usage.run_scenarios([
                usage.Scenario("app-gpu", with_gpu),
                usage.Scenario("app-sw", with_sw),
            ], runs=1, env={})
            mixed_report = usage.markdown(mixed)
            self.assertIn("Graphics backend: Direct3D 11 (windows), Software (offscreen)",
                          mixed_report)
            self.assertIn("| Graphics | Backend | Platform |", mixed_report)
            self.assertIn("| app-gpu | Direct3D 11 | windows |", mixed_report)
            self.assertIn("| app-sw | Software | offscreen |", mixed_report)

    def test_main_writes_top_level_graphics_backend_summary_to_json(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            bin_dir = root / "bin"
            bin_dir.mkdir()
            (bin_dir / f"ghostnote-cli{usage.EXE}").write_bytes(b"")
            work = root / "work"
            work.mkdir()
            (work / "large.ghost").write_bytes(b"g")
            (work / "huge.ghost").write_bytes(b"g")
            report_path = root / "report.json"
            from unittest import mock
            scenario_results = [{
                "name": "app: welcome pane, idle",
                "status": "passed",
                "failed": False,
                "timed_out": False,
                "runs": 1,
                "runs_asked": 1,
                "runs_done": 1,
                "runs_failed": 0,
                "runs_timed_out": 0,
                "failure_reasons": [],
                "run_results": [{"run": 1, "ok": True, "graphics_backend": "Metal (cocoa)"}],
                "wall_s": 1.0,
                "cpu_s": 0.2,
                "peak_ws_mib": 100.0,
                "peak_private_mib": None,
                "read_mib": 0.0,
                "written_mib": 0.0,
                "output_mib": None,
                "graphics_backend": "Metal (cocoa)",
                "graphics_api": "Metal",
                "graphics_platform": "cocoa",
            }]
            with mock.patch("usage.subprocess.run",
                            return_value=subprocess.CompletedProcess([], 0, "", "")), \
                    mock.patch("usage.run_scenarios", return_value=scenario_results):
                code = usage.main([
                    "--bin", str(bin_dir),
                    "--work", str(work),
                    "--tracks", "1", "--measures", "1", "--huge-measures", "1",
                    "--runs", "1", "--no-app", "--json", str(report_path),
                ])
            self.assertEqual(code, 0)
            payload = json.loads(report_path.read_text(encoding="utf-8"))
            self.assertEqual(payload["graphics_backend"], "Metal (cocoa)")
            self.assertEqual(payload["graphics_backends"], ["Metal (cocoa)"])


@unittest.skipUnless(usage.can_start_cold(), "a copy is left out of the file cache on Windows "
                     "and where posix_fadvise is")
class ColdStarts(unittest.TestCase):
    def test_a_fresh_copy_holds_every_file_and_replaces_the_one_before(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder) / "stage"
            (source / "bin").mkdir(parents=True)
            (source / "bin" / "ghostnote.txt").write_bytes(b"x" * 70000)
            (source / "share" / "sound").mkdir(parents=True)
            (source / "share" / "sound" / "font.sf3").write_bytes(b"y" * 5000)
            target = Path(folder) / "cold"
            usage.fresh_copy(source, target)
            (target / "left over").write_text("from the run before")
            copy = usage.fresh_copy(source, target)
            self.assertEqual(copy, target)
            self.assertEqual(sorted(f.relative_to(copy).as_posix() for f in copy.rglob("*")),
                             ["bin", "bin/ghostnote.txt", "share", "share/sound",
                              "share/sound/font.sf3"])
            self.assertEqual((copy / "bin" / "ghostnote.txt").stat().st_size, 70000)


class Marks(unittest.TestCase):
    def test_runs_are_merged_mark_by_mark_as_medians(self) -> None:
        runs = [[("start", _mark(100.0, 20, 300)), ("cycle 1 closed", _mark(110.0, 22, 310))],
                [("start", _mark(104.0, 21, 302)), ("cycle 1 closed", _mark(120.0, 24, 330))],
                [("start", _mark(102.0, 20, 301))]]
        merged = usage.merge_marks(runs)
        self.assertEqual([m["name"] for m in merged], ["start", "cycle 1 closed"])
        self.assertEqual(merged[0]["private_mib"], 102.0)
        self.assertEqual(merged[0]["threads"], 20)
        self.assertEqual(merged[1]["private_mib"], 115.0)
        self.assertEqual(merged[1]["handles"], 320)

    def test_growth_runs_from_the_second_closed_cycle_to_the_last(self) -> None:
        marks = [{"name": "start", **_mark(100.0, 20, 300)},
                 {"name": "cycle 1 open", **_mark(300.0, 30, 400)},
                 {"name": "cycle 1 closed", **_mark(130.0, 22, 320)},
                 {"name": "cycle 2 open", **_mark(310.0, 30, 400)},
                 {"name": "cycle 2 closed", **_mark(140.0, 23, 321)},
                 {"name": "cycle 3 open", **_mark(320.0, 30, 400)},
                 {"name": "cycle 3 closed", **_mark(141.5, 23, 324)}]
        self.assertEqual(usage.cycle_growth(marks), {
            "cycles": 3, "from": "cycle 2 closed", "to": "cycle 3 closed",
            "private_mib": 1.5, "threads": 0, "handles": 3, "gdi": 0, "user": 0,
            "over_start_mib": 41.5})

    def test_no_growth_without_two_closed_cycles(self) -> None:
        self.assertIsNone(usage.cycle_growth([{"name": "start", **_mark(100.0, 20, 300)}]))


@unittest.skipUnless(usage.WINDOWS or sys.platform.startswith("linux"),
                     "threads and handles are read on Windows and Linux")
class Counters(unittest.TestCase):
    def test_a_process_is_seen_with_its_threads_handles_and_switches(self) -> None:
        child = subprocess.Popen(
            [sys.executable, "-c", "import sys; print('ready', flush=True); sys.stdin.read()"],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        try:
            child.stdout.readline()
            # A process just started may not have been switched out yet: once
            # it waits on its input, it has.
            deadline = time.monotonic() + 5
            while True:
                counted = usage.process_counters(child)
                self.assertIsNotNone(counted)
                if sum(counted["switches"].values()) >= 1 or time.monotonic() > deadline:
                    break
                time.sleep(0.05)
            self.assertGreaterEqual(counted["threads"], 1)
            self.assertGreater(counted["handles"], 0)
            self.assertGreater(counted["ws_mib"], 0.0)
            self.assertGreaterEqual(sum(counted["switches"].values()), 1)
        finally:
            child.communicate(b"")

    def test_threads_are_keyed_by_id_and_start(self) -> None:
        class Own:
            pid = os.getpid()
            _handle = None

        keys = list(usage.process_counters(Own())["switches"])
        self.assertTrue(keys)
        self.assertTrue(all(isinstance(k, tuple) and len(k) == 2 for k in keys))

    def test_a_thread_started_is_counted(self) -> None:
        class Own:
            pid = os.getpid()
            _handle = None

        before = usage.process_counters(Own())["threads"]
        stop = threading.Event()
        extra = threading.Thread(target=stop.wait)
        extra.start()
        try:
            self.assertEqual(usage.process_counters(Own())["threads"], before + 1)
        finally:
            stop.set()
            extra.join()


class Tables(unittest.TestCase):
    def test_held_typing_and_cycles_each_get_a_table(self) -> None:
        results = [
            {"name": "cli: version", "runs": 1, "wall_s": 0.1, "cpu_s": 0.1, "peak_ws_mib": 10.0,
             "peak_private_mib": 5.0, "read_mib": 0.0, "written_mib": 0.0, "output_mib": None},
            {"name": "app: welcome pane, idle", "runs": 1, "wall_s": 11.0, "cpu_s": 1.0,
             "peak_ws_mib": 150.0, "peak_private_mib": 140.0, "read_mib": 1.0,
             "written_mib": 0.0, "output_mib": None, "hold_ready_s": 1.2,
             "hold_cpu_percent": 0.0, "hold_ws": 130.0, "hold_private": 120.0,
             "hold_wake_ups_per_s": 0.4, "hold_switches_per_s": 3.0,
             "hold_frames_per_s": 0.0, "hold_threads": 30, "hold_handles": 500},
            {"name": "app: type notes, one track", "runs": 1, "wall_s": 9.0, "cpu_s": 2.0,
             "peak_ws_mib": 260.0, "peak_private_mib": 300.0, "read_mib": 1.0,
             "written_mib": 0.0, "output_mib": None,
             **{f"keys_{k}": v for k, v in usage.parse_keys(KEYS).items()}},
            {"name": "app: cycles", "runs": 1, "wall_s": 90.0, "cpu_s": 40.0,
             "peak_ws_mib": 400.0, "peak_private_mib": 420.0, "read_mib": 30.0,
             "written_mib": 0.0, "output_mib": None,
             "marks": [{"name": "start", **_mark(100.0, 20, 300)},
                       {"name": "cycle 1 closed", **_mark(130.0, 22, 320)},
                       {"name": "cycle 2 closed", **_mark(131.0, 22, 320)}]},
        ]
        results.append({
            "name": "app: start as a person does, warm", "runs": 1, "wall_s": 3.9, "cpu_s": 1.1,
            "peak_ws_mib": 180.0, "peak_private_mib": 170.0, "read_mib": 40.0,
            "written_mib": 0.0, "output_mib": None, "start_from": "the process",
            **{"start_" + k: v for k, v in usage.parse_start(START).items() if k != "from"}})
        text = usage.markdown(results)
        self.assertIn("| app: start as a person does, warm | 41 | 120 | 160 | 512 | 690 | 830 |",
                      text)
        self.assertIn("| cli: version | 0.10 | 0.10 |", text)
        self.assertIn("| app: welcome pane, idle | 1.20 | 0.00 | 130.0 | 120.0 | 0.4 | 3.0 | 0.0 "
                      "| 30 | 500 |", text)
        self.assertIn("| app: type notes, one track | 39 / 40 | 12.5, 30.1, 41.0 | "
                      "3.2, 5.0, 6.4 |", text)
        self.assertIn("| app: cycles | cycle 2 closed | 131.0 | 141.0 | 22 | 320 | 40 | 30 |", text)
        self.assertIn("compare within one system only", text)
        self.assertIn("one core as 100 %", text)
        self.assertNotIn("| Audio blocks |", text)
        self.assertNotIn("Graphics backend:", text)


def _fake_python(script_path: Path, body: str) -> list[str]:
    script_path.write_text(body, encoding="utf-8")
    return [sys.executable, str(script_path)]


def _is_pid_alive(pid: int) -> bool:
    if usage.WINDOWS:
        import ctypes
        import ctypes.wintypes as wt
        k32 = ctypes.WinDLL("kernel32")
        k32.OpenProcess.restype = wt.HANDLE
        handle = k32.OpenProcess(0x1000, False, pid)
        if not handle:
            return False
        try:
            code = wt.DWORD()
            if not k32.GetExitCodeProcess(handle, ctypes.byref(code)):
                return False
            return code.value == 259  # STILL_ACTIVE
        finally:
            k32.CloseHandle(handle)
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        return False
    except PermissionError:
        return True
    return True


class ScenarioReliability(unittest.TestCase):
    def test_every_run_is_kept_and_one_failed_run_fails_the_scenario(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            counter = root / "count.txt"
            prog = _fake_python(root / "flaky.py", f"""
import pathlib, sys
p = pathlib.Path({str(counter)!r})
n = int(p.read_text()) + 1 if p.exists() else 1
p.write_text(str(n))
print(f"run {{n}}")
if n == 2:
    sys.exit(3)
""")
            results = usage.run_scenarios([usage.Scenario("flaky", prog)], runs=3, env={})
            self.assertEqual(len(results), 1)
            row = results[0]
            self.assertTrue(row["failed"])
            self.assertFalse(row["timed_out"])
            self.assertEqual(row["status"], "failed")
            self.assertEqual(row["runs_asked"], 3)
            self.assertEqual(row["runs_done"], 3)
            self.assertEqual(row["runs_failed"], 1)
            self.assertEqual(row["failure_reasons"], ["exit 3"])
            self.assertEqual([r["ok"] for r in row["run_results"]], [True, False, True])
            self.assertEqual([r["exit_code"] for r in row["run_results"]], [0, 3, 0])
            self.assertNotIn("wall_s", row)
            report = usage.markdown(results)
            self.assertIn("failed (1/3 failed: exit 3)", report)

    def test_passing_runs_keep_every_run_and_compute_medians(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            out_file = root / "out.bin"
            prog = _fake_python(root / "ok.py", f"""
import pathlib
pathlib.Path({str(out_file)!r}).write_bytes(b"abc" * 1024)
print("done")
""")
            results = usage.run_scenarios(
                [usage.Scenario("ok", prog, output=out_file)], runs=3, env={})
            row = results[0]
            self.assertFalse(row["failed"])
            self.assertEqual(row["status"], "passed")
            self.assertEqual(row["runs_asked"], 3)
            self.assertEqual(row["runs_done"], 3)
            self.assertEqual(row["runs_failed"], 0)
            self.assertEqual(len(row["run_results"]), 3)
            self.assertGreater(row["output_mib"], 0.0)

    def test_empty_only_selection_fails_with_clear_message(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            bin_dir = root / "bin"
            bin_dir.mkdir()
            (bin_dir / f"ghostnote-cli{usage.EXE}").write_bytes(b"")
            work = root / "work"
            work.mkdir()
            (work / "large.ghost").write_bytes(b"g")
            (work / "huge.ghost").write_bytes(b"g")
            from unittest import mock
            stderr = io.StringIO()
            with mock.patch("usage.subprocess.run",
                            return_value=subprocess.CompletedProcess([], 0, "", "")), \
                    mock.patch("sys.stderr", stderr):
                code = usage.main([
                    "--bin", str(bin_dir),
                    "--work", str(work),
                    "--tracks", "1", "--measures", "1", "--huge-measures", "1",
                    "--no-app", "--only", "no-such-scenario-anywhere",
                ])
            self.assertNotEqual(code, 0)
            self.assertIn("no scenarios selected", stderr.getvalue())

    def test_main_exits_nonzero_when_any_scenario_fails(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            bin_dir = root / "bin"
            bin_dir.mkdir()
            (bin_dir / f"ghostnote-cli{usage.EXE}").write_bytes(b"")
            work = root / "work"
            work.mkdir()
            (work / "large.ghost").write_bytes(b"g")
            (work / "huge.ghost").write_bytes(b"g")
            from unittest import mock
            failed_result = [{
                "name": "cli: version (start and quit)",
                "status": "failed",
                "failed": True,
                "timed_out": False,
                "runs": 1,
                "runs_asked": 1,
                "runs_done": 1,
                "runs_failed": 1,
                "runs_timed_out": 0,
                "failure_reasons": ["exit 2"],
                "run_results": [],
            }]
            with mock.patch("usage.subprocess.run",
                            return_value=subprocess.CompletedProcess([], 0, "", "")), \
                    mock.patch("usage.run_scenarios", return_value=failed_result):
                code = usage.main([
                    "--bin", str(bin_dir),
                    "--work", str(work),
                    "--tracks", "1", "--measures", "1", "--huge-measures", "1",
                    "--runs", "1", "--no-app", "--only", "version",
                ])
            self.assertNotEqual(code, 0)


class DeadlinesAndTruncatedOutput(unittest.TestCase):
    def test_hanging_process_and_grandchild_are_stopped_by_deadline(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            pid_file = root / "grandchild.pid"
            prog = _fake_python(root / "hang.py", f"""
import pathlib, signal, subprocess, sys, time
if hasattr(signal, "SIGTERM"):
    signal.signal(signal.SIGTERM, signal.SIG_IGN)
child = subprocess.Popen(
    [sys.executable, "-c",
     "import signal, time; "
     "hasattr(signal, 'SIGTERM') and signal.signal(signal.SIGTERM, signal.SIG_IGN); "
     "time.sleep(15)"],
)
pathlib.Path({str(pid_file)!r}).write_text(str(child.pid))
time.sleep(15)
""")
            # The deadline must leave two Python interpreters time to start
            # (the scenario's and the grandchild's), which takes well over a
            # second on a loaded Windows machine, and still end long before
            # their 15 s sleeps.
            t0 = time.perf_counter()
            results = usage.run_scenarios(
                [usage.Scenario("hang", prog, timeout=4.0)], runs=1, env={})
            elapsed = time.perf_counter() - t0
            self.assertLess(elapsed, 10.0)
            row = results[0]
            self.assertTrue(row["failed"])
            self.assertTrue(row["timed_out"])
            self.assertEqual(row["status"], "timed_out")
            self.assertEqual(row["runs_timed_out"], 1)
            self.assertTrue(row["run_results"][0]["timed_out"])
            self.assertIn("timed out", row["failure_reasons"][0])
            self.assertIn("timed out", usage.markdown(results))
            self.assertTrue(pid_file.exists(), "grandchild should have started before deadline")
            gpid = int(pid_file.read_text())
            # Give the OS a brief moment to finalize process table state after kill.
            deadline = time.monotonic() + 2.0
            while _is_pid_alive(gpid) and time.monotonic() < deadline:
                time.sleep(0.05)
            self.assertFalse(_is_pid_alive(gpid), f"grandchild {gpid} outlived deadline")

    def test_early_exit_during_hold_does_not_wait_for_timeout(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            prog = _fake_python(root / "early.py", "print('hold: 1 s', flush=True)\n")
            t0 = time.perf_counter()
            results = usage.run_scenarios(
                [usage.Scenario("early-hold", prog, hold=1.0, timeout=30.0)], runs=1, env={})
            elapsed = time.perf_counter() - t0
            self.assertLess(elapsed, 5.0)
            self.assertTrue(results[0]["failed"])
            self.assertFalse(results[0]["timed_out"])
            self.assertIn("missing held summary", results[0]["failure_reasons"][0])

    def test_truncated_output_and_missing_output_file_fail(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            trunc_keys = _fake_python(root / "trunc_keys.py", "print('keys: 40 typed')\n")
            trunc_cycles = _fake_python(root / "trunc_cycles.py", "print('no marks here')\n")
            no_file = _fake_python(root / "no_file.py", "print('ok')\n")
            empty_file_path = root / "empty.bin"
            empty_file = _fake_python(
                root / "empty_file.py",
                f"import pathlib; pathlib.Path({str(empty_file_path)!r}).write_bytes(b'')\n",
            )
            scenarios = [
                usage.Scenario("keys", [*trunc_keys, "--type-notes", "40"]),
                usage.Scenario("cycles", [*trunc_cycles, "--cycles", "2"]),
                usage.Scenario("missing-out", no_file, output=root / "never_created.bin"),
                usage.Scenario("empty-out", empty_file, output=empty_file_path),
            ]
            results = usage.run_scenarios(scenarios, runs=1, env={})
            self.assertTrue(all(r["failed"] for r in results))
            self.assertIn("missing keys summary", results[0]["failure_reasons"][0])
            self.assertIn("missing cycle marks", results[1]["failure_reasons"][0])
            self.assertIn("missing output file", results[2]["failure_reasons"][0])
            self.assertIn("empty output file", results[3]["failure_reasons"][0])


class PackageDiscoveryAndCounters(unittest.TestCase):
    def test_package_binaries_located_for_windows_linux_and_macos(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            win = root / "win-stage"
            (win / "bin").mkdir(parents=True)
            (win / "bin" / "ghostnote.exe").write_bytes(b"app")
            (win / "bin" / "ghostnote-cli.exe").write_bytes(b"cli")
            win_prog = usage.find_programs(stage=win, system="Windows")
            self.assertEqual(win_prog.app, win / "bin" / "ghostnote.exe")
            self.assertEqual(win_prog.cli, win / "bin" / "ghostnote-cli.exe")
            self.assertEqual(win_prog.soundfonts_dir, win / "share" / "ghostnote" / "soundfonts")

            lin = root / "lin-stage"
            (lin / "bin").mkdir(parents=True)
            (lin / "bin" / "ghostnote").write_bytes(b"app")
            (lin / "bin" / "ghostnote-cli").write_bytes(b"cli")
            lin_prog = usage.find_programs(stage=lin, system="Linux")
            self.assertEqual(lin_prog.app, lin / "bin" / "ghostnote")
            self.assertEqual(lin_prog.cli, lin / "bin" / "ghostnote-cli")

            mac = root / "mac-stage"
            macos = mac / "ghostnote.app" / "Contents" / "MacOS"
            macos.mkdir(parents=True)
            (macos / "ghostnote").write_bytes(b"app123")
            (macos / "ghostnote-cli").write_bytes(b"cli1")
            mac_prog = usage.find_programs(stage=mac, system="Darwin")
            self.assertEqual(mac_prog.tools_dir, macos)
            self.assertEqual(mac_prog.app, macos / "ghostnote")
            self.assertEqual(mac_prog.cli, macos / "ghostnote-cli")
            self.assertEqual(
                mac_prog.soundfonts_dir,
                mac / "ghostnote.app" / "Contents" / "Resources" / "soundfonts",
            )
            sz = usage.sizes(None, mac, programs=mac_prog)
            self.assertIn("ghostnote", sz["programs"])
            self.assertIn("ghostnote-cli", sz["programs"])

            mac_build_bin = root / "mac-build-bin"
            (mac_build_bin / "ghostnote.app" / "Contents" / "MacOS").mkdir(parents=True)
            (mac_build_bin / "ghostnote.app" / "Contents" / "MacOS" / "ghostnote").write_bytes(b"a")
            (mac_build_bin / "ghostnote-cli").write_bytes(b"c")
            mac_build = usage.find_programs(bin_dir=mac_build_bin, system="Darwin")
            self.assertEqual(
                mac_build.app,
                mac_build_bin / "ghostnote.app" / "Contents" / "MacOS" / "ghostnote",
            )
            self.assertEqual(mac_build.cli, mac_build_bin / "ghostnote-cli")

    def test_missing_linux_rssanon_is_none_with_reason_never_zero(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            proc = Path(folder) / "1234"
            (proc / "task" / "1234").mkdir(parents=True)
            (proc / "fd").mkdir()
            (proc / "fd" / "0").write_text("")
            (proc / "status").write_text("Name:\tprog\nVmRSS:\t20480 kB\nThreads:\t4\n")
            (proc / "task" / "1234" / "status").write_text("voluntary_ctxt_switches:\t5\n")
            (proc / "task" / "1234" / "stat").write_text("1234 (prog) S " + " ".join(["0"] * 20))
            counted = usage._read_linux_proc_counters(proc)
            self.assertIsNotNone(counted)
            self.assertIsNone(counted["private_mib"])
            self.assertIn("RssAnon", counted["missing"]["private_mib"])
            self.assertIsNone(counted["gdi"])
            self.assertAlmostEqual(counted["ws_mib"], 20.0)

            (proc / "status").write_text(
                "Name:\tprog\nVmRSS:\t20480 kB\nRssAnon:\t10240 kB\nThreads:\t4\n")
            with_anon = usage._read_linux_proc_counters(proc)
            self.assertAlmostEqual(with_anon["private_mib"], 10.0)
            self.assertNotIn("private_mib", with_anon["missing"])

    def test_counter_definitions_reflect_platform_sources_and_report_empty_reasons(self) -> None:
        win_defs = usage.counter_definitions("Windows")
        lin_defs = usage.counter_definitions("Linux")
        mac_defs = usage.counter_definitions("Darwin")
        self.assertIn("PrivateUsage", win_defs["private_mib"]["source"])
        self.assertIn("RssAnon", lin_defs["private_mib"]["source"])
        self.assertIn("unavailable", mac_defs["private_mib"]["source"])
        self.assertIn("one core = 100 %", win_defs["hold_cpu_percent"]["measures"])

        lin_text = usage.markdown([{
            "name": "cli: version", "runs": 1, "wall_s": 0.1, "cpu_s": 0.1,
            "peak_ws_mib": 10.0, "peak_private_mib": None, "read_mib": 0.0,
            "written_mib": 0.0, "output_mib": None,
            "missing": {"peak_private_mib": "os.wait4 rusage does not report private memory"},
        }], system="Linux")
        self.assertIn("Peak RSS MiB", lin_text)
        self.assertIn("Empty counters", lin_text)
        self.assertIn("peak_private_mib", lin_text)


class Ps02Baselines(unittest.TestCase):
    def test_write_blank_song_creates_one_whole_rest_measure_with_zero_notes(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            xml = Path(folder) / "blank.musicxml"
            self.assertEqual(usage.write_blank_song(xml), 0)
            text = xml.read_text(encoding="utf-8")
            self.assertIn("<work-title>Blank Song</work-title>", text)
            self.assertEqual(text.count('<score-part id="'), 1)
            self.assertEqual(text.count("<measure number="), 1)
            self.assertIn("<rest/>", text)
            self.assertNotIn("<pitch>", text)

    def test_parse_pages_kept_worker_counts_and_cycles_summary(self) -> None:
        sample = (
            "pages kept: 7\r\n"
            "layouts: 5 asked, 3 run, 1 skipped, 1 stale\r\n"
            "sequences: 4 asked, 2 run, 2 skipped, 0 stale\r\n"
            "cycles: 20 cycles\r\n"
        )
        self.assertEqual(usage.parse_pages_kept(sample), 7)
        self.assertIsNone(usage.parse_pages_kept(HELD.replace("pages kept: 3\n", "")))
        self.assertEqual(usage.parse_worker_counts(sample), {
            "layouts": {"asked": 5, "run": 3, "skipped": 1, "stale": 1},
            "sequences": {"asked": 4, "run": 2, "skipped": 2, "stale": 0},
        })
        self.assertEqual(usage.parse_cycles_summary(sample), {"cycles": 20})
        self.assertIsNone(usage.parse_cycles_summary(HELD))
        self.assertEqual(usage.expected_cycle_count(["app", "--cycles", "20", "a.ghost"]), 20)
        self.assertIsNone(usage.expected_cycle_count(["app", "--hold", "2"]))
        self.assertIsNone(usage.expected_cycle_count(["app", "--cycles"]))

    def test_ps02_timing_spans_derives_same_clock_spans_and_marks_missing(self) -> None:
        row = {
            "name": "app: large song open and idle",
            "start_from": "the process",
            "start_main_ms": 41.2,
            "start_application_ms": 120.5,
            "start_engine_ms": 160.0,
            "start_loaded_ms": 512.3,
            "start_first_frame_ms": 690.4,
            "start_sound_restored_ms": 830.1,
            "hold_ready_s": 0.95,
        }
        spans = usage.ps02_timing_spans(row)
        self.assertAlmostEqual(spans["pre_main_ms"], 41.2)
        self.assertAlmostEqual(spans["app_init_ms"], 79.3)
        self.assertAlmostEqual(spans["before_engine_ms"], 39.5)
        self.assertAlmostEqual(spans["qml_creation_ms"], 352.3)
        self.assertAlmostEqual(spans["first_paint_ms"], 690.4)
        self.assertAlmostEqual(spans["first_paint_after_load_ms"], 178.1)
        self.assertAlmostEqual(spans["sound_restored_ms"], 830.1)
        self.assertAlmostEqual(spans["sound_restored_after_load_ms"], 317.8)
        self.assertAlmostEqual(spans["hold_ready_s"], 0.95)
        for absent in ("request_ms", "resources_ms", "layout_ms",
                       "first_usable_frame_ms", "audio_readiness_ms"):
            self.assertIsNone(spans[absent])
            self.assertIn(absent, spans["missing"])
            self.assertTrue(spans["missing"][absent])

        from_main = usage.ps02_timing_spans({
            "name": "app: blank song open and idle",
            "start_from": "main",
            "start_main_ms": 0.0,
            "start_application_ms": 50.0,
        })
        self.assertIsNone(from_main["pre_main_ms"])
        self.assertIn("from main", from_main["missing"]["pre_main_ms"])
        self.assertIsNone(from_main["qml_creation_ms"])
        self.assertIn("qml_creation_ms", from_main["missing"])
        self.assertIsNone(from_main["sound_restored_ms"])
        self.assertIn("sound_restored_ms", from_main["missing"])

    def test_ps02_cycle_baseline_classifies_growth_and_reports_deferred_hooks(self) -> None:
        marks = [{"name": "start", **_mark(100.0, 20, 300)}]
        for i in range(1, 21):
            marks.append({"name": f"cycle {i} open", **_mark(250.0 + i, 24, 340)})
            marks.append({"name": f"cycle {i} closed", **_mark(130.0 + i * 2.0, 22, 320)})
        mem_only = usage.ps02_cycle_baseline(
            marks, name="app: 20 cycles", pages_kept=0, cycles_expected=20)
        self.assertEqual(mem_only["cycles_closed"], 20)
        self.assertEqual(mem_only["baseline_mark"], "cycle 2 closed")
        self.assertEqual(mem_only["final_mark"], "cycle 20 closed")
        self.assertAlmostEqual(mem_only["deltas_from_baseline"]["private_mib"], 36.0)
        self.assertAlmostEqual(mem_only["deltas_from_baseline"]["ws_mib"], 36.0)
        self.assertAlmostEqual(mem_only["over_start"]["private_mib"], 70.0)
        self.assertAlmostEqual(mem_only["peak_closed"]["private_mib"], 170.0)
        self.assertEqual(len(mem_only["closed_series"]), 20)
        self.assertEqual(mem_only["pages_kept_end"], 0)
        self.assertIsNone(mem_only["retained_objects_delta"])
        self.assertFalse(mem_only["detach_dock_covered"])
        self.assertEqual(mem_only["growth_pattern"], "memory-only-growth")
        self.assertIn("retained_objects_delta", mem_only["missing"])
        self.assertIn("detach_dock_covered", mem_only["missing"])

        mixed_marks = [
            {"name": "start", **_mark(100.0, 20, 300)},
            {"name": "cycle 1 closed", **_mark(120.0, 21, 305)},
            {"name": "cycle 2 closed", **_mark(125.0, 21, 305)},
            {"name": "cycle 3 closed", **_mark(140.0, 22, 310)},
        ]
        self.assertEqual(usage.ps02_cycle_baseline(mixed_marks)["growth_pattern"], "mixed-growth")

        res_marks = [
            {"name": "start", **_mark(100.0, 20, 300)},
            {"name": "cycle 1 closed", **_mark(120.0, 21, 305)},
            {"name": "cycle 2 closed", **_mark(125.0, 21, 305)},
            {"name": "cycle 3 closed", **_mark(125.0, 22, 305)},
        ]
        self.assertEqual(usage.ps02_cycle_baseline(res_marks)["growth_pattern"], "resource-growth")

        flat_marks = [
            {"name": "start", **_mark(100.0, 20, 300)},
            {"name": "cycle 1 closed", **_mark(120.0, 21, 305)},
            {"name": "cycle 2 closed", **_mark(125.0, 21, 305)},
            {"name": "cycle 3 closed", **_mark(124.5, 21, 305)},
        ]
        self.assertEqual(usage.ps02_cycle_baseline(flat_marks)["growth_pattern"], "flat")

        short = usage.ps02_cycle_baseline([{"name": "cycle 1 closed", **_mark(120.0, 21, 305)}])
        self.assertEqual(short["growth_pattern"], "unavailable")
        self.assertIn("deltas_from_baseline", short["missing"])

    def test_truncated_or_mismatched_cycle_runs_fail_explicitly(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            short_cycles = _fake_python(root / "short_cycles.py", (
                "print('mark: start', flush=True)\n"
                "print('mark: cycle 1 closed', flush=True)\n"
            ))
            mismatch = _fake_python(root / "mismatch.py", (
                "print('mark: start', flush=True)\n"
                "print('mark: cycle 1 closed', flush=True)\n"
                "print('mark: cycle 2 closed', flush=True)\n"
                "print('cycles: 1 cycles', flush=True)\n"
            ))
            complete = _fake_python(root / "complete.py", (
                "print('mark: start', flush=True)\n"
                "print('mark: cycle 1 open', flush=True)\n"
                "print('mark: cycle 1 closed', flush=True)\n"
                "print('mark: cycle 2 open', flush=True)\n"
                "print('mark: cycle 2 closed', flush=True)\n"
                "print('pages kept: 0', flush=True)\n"
                "print('layouts: 4 asked, 3 run, 1 skipped, 0 stale', flush=True)\n"
                "print('sequences: 2 asked, 2 run, 0 skipped, 0 stale', flush=True)\n"
                "print('cycles: 2 cycles', flush=True)\n"
            ))
            results = usage.run_scenarios([
                usage.Scenario("short", [*short_cycles, "--cycles", "3"]),
                usage.Scenario("mismatch", [*mismatch, "--cycles", "2"]),
                usage.Scenario("complete", [*complete, "--cycles", "2"]),
            ], runs=1, env={})
            self.assertTrue(results[0]["failed"])
            self.assertIn("expected 3 closed cycles, saw 1", results[0]["failure_reasons"][0])
            self.assertTrue(results[1]["failed"])
            self.assertIn("expected 2 cycles summary, saw 1", results[1]["failure_reasons"][0])
            self.assertFalse(results[2]["failed"])
            self.assertEqual(results[2]["pages_kept"], 0)
            self.assertEqual(results[2]["worker_counts"]["layouts"]["run"], 3)
            self.assertEqual(results[2]["ps02_cycles"]["cycles_closed"], 2)
            self.assertFalse(results[2]["ps02_cycles"]["detach_dock_covered"])
            self.assertIn("ps02_retained_objects_delta", results[2]["missing"])

    def test_held_run_populates_ps02_spans_worker_counts_and_markdown(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            held_app = _fake_python(root / "held_app.py", (
                f"print({START.strip()!r}, flush=True)\n"
                "print('hold: 0.6 s', flush=True)\n"
                "import time; time.sleep(1.0)\n"
                "print('held: 0.3 s, 1 wake-ups, 0 frames', flush=True)\n"
                "print('pages kept: 4', flush=True)\n"
                "print('layouts: 2 asked, 2 run, 0 skipped, 0 stale', flush=True)\n"
                "print('sequences: 1 asked, 1 run, 0 skipped, 0 stale', flush=True)\n"
            ))
            results = usage.run_scenarios([
                usage.Scenario("app: blank song open and idle", [held_app[0], held_app[1]], hold=0.6),
            ], runs=1, env={})
            row = results[0]
            self.assertFalse(row["failed"])
            self.assertAlmostEqual(row["ps02_spans"]["qml_creation_ms"], 352.3)
            self.assertAlmostEqual(row["ps02_spans"]["first_paint_ms"], 690.4)
            self.assertIsNone(row["ps02_spans"]["first_usable_frame_ms"])
            self.assertIn("ps02_request_ms", row["missing"])
            self.assertEqual(row["pages_kept"], 4)
            self.assertEqual(row["worker_counts"]["sequences"]["asked"], 1)
            report = usage.markdown(results)
            self.assertIn("| PS-02 span (ms) | Request | Resources | QML creation |", report)
            self.assertIn("352.3", report)
            self.assertIn("PS-02 deferred app hooks:", report)

            cycle_row = {
                "name": "app: 20 cycles", "runs": 1, "wall_s": 10.0, "cpu_s": 5.0,
                "peak_ws_mib": 200.0, "peak_private_mib": 210.0, "read_mib": 1.0,
                "written_mib": 0.0, "output_mib": None,
                "marks": [{"name": "start", **_mark(100.0, 20, 300)},
                          {"name": "cycle 1 closed", **_mark(120.0, 21, 305)},
                          {"name": "cycle 2 closed", **_mark(125.0, 21, 305)},
                          {"name": "cycle 3 closed", **_mark(126.0, 21, 305)}],
            }
            cycle_row["ps02_cycles"] = usage.ps02_cycle_baseline(
                cycle_row["marks"], name=cycle_row["name"], cycles_expected=3)
            cycle_report = usage.markdown([cycle_row])
            self.assertIn("| PS-02 cycle baseline | Warmed -> Final |", cycle_report)
            self.assertIn("no (deferred)", cycle_report)

    def test_main_ps02_selects_matrix_writes_section_and_validates_flags(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            bin_dir = root / "bin"
            bin_dir.mkdir()
            (bin_dir / f"ghostnote-cli{usage.EXE}").write_bytes(b"")
            (bin_dir / f"ghostnote{usage.EXE}").write_bytes(b"")
            work = root / "work"
            work.mkdir()
            for stem in ("blank", "typical", "large", "huge"):
                (work / f"{stem}.ghost").write_bytes(b"g")
            typical_file = root / "band.gp"
            typical_file.write_bytes(b"band")
            report_path = root / "ps02.json"
            captured: list[str] = []

            def fake_run(cmd, **_kwargs):
                if "--help" in cmd:
                    return subprocess.CompletedProcess(cmd, 0, "--hold --cycles --settings", "")
                return subprocess.CompletedProcess(cmd, 0, "", "")

            def fake_scenarios(scenarios, _runs, _env, timeout=900.0):
                captured.extend(s.name for s in scenarios)
                return []

            from unittest import mock
            with mock.patch("usage.subprocess.run", side_effect=fake_run), \
                    mock.patch("usage.run_scenarios", side_effect=fake_scenarios):
                # Returns 1 because fake_scenarios returned empty list, after populating captured.
                usage.main([
                    "--bin", str(bin_dir), "--work", str(work),
                    "--tracks", "1", "--measures", "1", "--huge-measures", "1",
                    "--typical-tracks", "2", "--typical-measures", "2",
                    "--ps02", "--runs", "1", "--json", str(report_path),
                ])
            self.assertEqual(captured, [
                "app: welcome pane, idle",
                "app: blank song open and idle",
                "app: typical song open and idle",
                "app: large song open and idle",
                "app: 20 cycles of open, edit, views, undo, close (blank, typical, large)",
            ])

            def fake_pass(scenarios, _runs, _env, timeout=900.0):
                return [{
                    "name": scenarios[0].name,
                    "status": "passed",
                    "failed": False,
                    "timed_out": False,
                    "runs": 1,
                    "wall_s": 1.0,
                    "cpu_s": 0.2,
                    "peak_ws_mib": 100.0,
                    "peak_private_mib": 90.0,
                    "read_mib": 0.0,
                    "written_mib": 0.0,
                    "output_mib": None,
                    "ps02_spans": usage.ps02_timing_spans({
                        "name": scenarios[0].name,
                        "start_from": "the process",
                        "start_main_ms": 10.0,
                        "start_application_ms": 30.0,
                        "start_engine_ms": 40.0,
                        "start_loaded_ms": 100.0,
                        "start_first_frame_ms": 130.0,
                    }),
                }]

            with mock.patch("usage.subprocess.run", side_effect=fake_run), \
                    mock.patch("usage.run_scenarios", side_effect=fake_pass):
                code = usage.main([
                    "--bin", str(bin_dir), "--work", str(work),
                    "--tracks", "1", "--measures", "1", "--huge-measures", "1",
                    "--typical", str(typical_file),
                    "--ps02", "--runs", "1", "--json", str(report_path),
                ])
            self.assertEqual(code, 0)
            payload = json.loads(report_path.read_text(encoding="utf-8"))
            self.assertEqual(set(payload["ps02"]["fixtures"]), {"blank", "typical", "large"})
            self.assertEqual(payload["ps02"]["fixtures"]["typical"]["path"], str(typical_file.resolve()))
            self.assertEqual(len(payload["ps02"]["timing"]), 1)
            self.assertTrue(payload["ps02"]["deferred_app_hooks"])

            # Validation failures and missing app flags
            stderr = io.StringIO()
            def fake_minimal_help(cmd, **_kwargs):
                return subprocess.CompletedProcess(cmd, 0, "", "")
            with mock.patch("usage.subprocess.run", side_effect=fake_minimal_help), \
                    mock.patch("sys.stderr", stderr):
                self.assertNotEqual(usage.main([
                    "--bin", str(bin_dir), "--work", str(work),
                    "--tracks", "1", "--measures", "1", "--huge-measures", "1",
                    "--ps02", "--runs", "1",
                ]), 0)
            self.assertIn("lacks --hold", stderr.getvalue())
            self.assertIn("lacks --cycles", stderr.getvalue())
            self.assertNotEqual(usage.main(["--bin", str(bin_dir), "--ps02", "--no-app"]), 0)
            self.assertNotEqual(usage.main([
                "--bin", str(bin_dir), "--typical", str(root / "missing.gp"), "--no-app",
            ]), 0)
            self.assertNotEqual(usage.main(["--bin", str(bin_dir), "--cycles", "0", "--no-app"]), 0)


if __name__ == "__main__":
    unittest.main()
