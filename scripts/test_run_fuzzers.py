# SPDX-License-Identifier: AGPL-3.0-or-later
"""Tests for scripts/run_fuzzers.py, run by `ghostnote.py check`."""

from __future__ import annotations

import io
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest import mock

import run_fuzzers


def _make_fake_workspace(root: Path, targets: tuple[str, ...] = run_fuzzers.FUZZER_TARGETS,
                         suffix: str = "") -> tuple[Path, Path, Path]:
    build_dir = root / "build" / "fuzz"
    bin_dir = build_dir / "bin"
    corpus_dir = root / "tests" / "fuzz" / "corpus"
    artifacts_dir = build_dir / "artifacts"
    bin_dir.mkdir(parents=True)
    for target in targets:
        (bin_dir / f"{target}{suffix}").write_bytes(b"binary")
        target_corpus = corpus_dir / target
        target_corpus.mkdir(parents=True)
        (target_corpus / "seed.bin").write_bytes(b"seed-data")
    return build_dir, corpus_dir, artifacts_dir


class DiscoverPlansTest(unittest.TestCase):
    def test_discovers_all_ten_targets(self) -> None:
        self.assertEqual(len(run_fuzzers.FUZZER_TARGETS), 10)
        with tempfile.TemporaryDirectory() as folder:
            build_dir, corpus_dir, artifacts_dir = _make_fake_workspace(Path(folder))
            plans = run_fuzzers.discover_plans(
                build_dir=build_dir,
                corpus_dir=corpus_dir,
                artifacts_dir=artifacts_dir,
                exe_suffix="",
            )
            self.assertEqual([p.target for p in plans], list(run_fuzzers.FUZZER_TARGETS))

    def test_rejects_unknown_missing_binary_and_empty_corpus(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            build_dir, corpus_dir, artifacts_dir = _make_fake_workspace(root)
            with self.assertRaises(ValueError):
                run_fuzzers.discover_plans(
                    build_dir=build_dir,
                    corpus_dir=corpus_dir,
                    artifacts_dir=artifacts_dir,
                    targets=["fuzz_nonexistent"],
                    exe_suffix="",
                )
            (build_dir / "bin" / "fuzz_wav").unlink()
            with self.assertRaises(FileNotFoundError):
                run_fuzzers.discover_plans(
                    build_dir=build_dir,
                    corpus_dir=corpus_dir,
                    artifacts_dir=artifacts_dir,
                    targets=["fuzz_wav"],
                    exe_suffix="",
                )
            (corpus_dir / "fuzz_flac" / "seed.bin").unlink()
            with self.assertRaises(ValueError):
                run_fuzzers.discover_plans(
                    build_dir=build_dir,
                    corpus_dir=corpus_dir,
                    artifacts_dir=artifacts_dir,
                    targets=["fuzz_flac"],
                    exe_suffix="",
                )


class EnvAndCommandTest(unittest.TestCase):
    def test_fuzzer_env_sets_sanitize_preset_options(self) -> None:
        env = run_fuzzers.fuzzer_env({"PATH": "/usr/bin"})
        self.assertEqual(env["ASAN_OPTIONS"], run_fuzzers.DEFAULT_ASAN_OPTIONS)
        self.assertEqual(env["UBSAN_OPTIONS"], run_fuzzers.DEFAULT_UBSAN_OPTIONS)

    def test_fuzzer_env_preserves_explicit_overrides(self) -> None:
        env = run_fuzzers.fuzzer_env({"ASAN_OPTIONS": "custom=1", "UBSAN_OPTIONS": "halt=0"})
        self.assertEqual(env["ASAN_OPTIONS"], "custom=1")
        self.assertEqual(env["UBSAN_OPTIONS"], "halt=0")

    def test_build_command_passes_libfuzzer_flags_and_trailing_artifact_prefix(self) -> None:
        plan = run_fuzzers.FuzzerPlan(
            target="fuzz_wav",
            binary=Path("/build/fuzz/bin/fuzz_wav"),
            seed_corpus=Path("/repo/tests/fuzz/corpus/fuzz_wav"),
            artifacts_dir=Path("/build/fuzz/artifacts/fuzz_wav"),
        )
        cmd = run_fuzzers.build_command(
            plan,
            Path("/tmp/work"),
            seconds=30,
            rss_limit_mb=2048,
            timeout=15,
        )
        self.assertEqual(
            cmd,
            [
                str(plan.binary),
                "-max_total_time=30",
                "-rss_limit_mb=2048",
                "-timeout=15",
                "-print_final_stats=1",
                "-artifact_prefix=/build/fuzz/artifacts/fuzz_wav/",
                str(Path("/tmp/work")),
            ],
        )


class RunTargetTest(unittest.TestCase):
    def test_copies_corpus_into_temp_dir_without_mutating_repo_seeds(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            build_dir, corpus_dir, artifacts_dir = _make_fake_workspace(
                Path(folder), targets=("fuzz_wav",)
            )
            [plan] = run_fuzzers.discover_plans(
                build_dir=build_dir,
                corpus_dir=corpus_dir,
                artifacts_dir=artifacts_dir,
                targets=["fuzz_wav"],
                exe_suffix="",
            )

            def fake_run(cmd: list[str], **_kwargs: object) -> subprocess.CompletedProcess[str]:
                work_corpus = Path(cmd[-1])
                self.assertNotEqual(work_corpus, plan.seed_corpus)
                self.assertTrue((work_corpus / "seed.bin").is_file())
                (work_corpus / "mutated-input").write_bytes(b"mutated")
                return subprocess.CompletedProcess(cmd, 0)

            with mock.patch("run_fuzzers.subprocess.run", side_effect=fake_run):
                result = run_fuzzers.run_target(
                    plan,
                    seconds=15,
                    rss_limit_mb=2048,
                    timeout=15,
                    env=run_fuzzers.fuzzer_env({}),
                )

            self.assertTrue(result.ok)
            self.assertEqual([p.name for p in plan.seed_corpus.iterdir()], ["seed.bin"])

    def test_reports_crash_artifacts_on_nonzero_exit(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            build_dir, corpus_dir, artifacts_dir = _make_fake_workspace(
                Path(folder), targets=("fuzz_flac",)
            )
            [plan] = run_fuzzers.discover_plans(
                build_dir=build_dir,
                corpus_dir=corpus_dir,
                artifacts_dir=artifacts_dir,
                targets=["fuzz_flac"],
                exe_suffix="",
            )

            def fake_crash(cmd: list[str], **_kwargs: object) -> subprocess.CompletedProcess[str]:
                prefix_arg = next(a for a in cmd if a.startswith("-artifact_prefix="))
                prefix = prefix_arg.split("=", 1)[1]
                Path(f"{prefix}crash-deadbeef").write_bytes(b"boom")
                return subprocess.CompletedProcess(cmd, 77)

            stderr = io.StringIO()
            with mock.patch("run_fuzzers.subprocess.run", side_effect=fake_crash), \
                    mock.patch("sys.stderr", stderr):
                results = run_fuzzers.run_all([plan], seconds=15, env={})

            self.assertEqual(len(results), 1)
            self.assertFalse(results[0].ok)
            self.assertEqual(results[0].returncode, 77)
            self.assertEqual([p.name for p in results[0].artifacts], ["crash-deadbeef"])
            self.assertIn("crash-deadbeef", stderr.getvalue())


if __name__ == "__main__":
    unittest.main()
