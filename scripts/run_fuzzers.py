#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Discovers and runs all coverage-guided libFuzzer reader targets (SEC-14).

Copies each target's seed corpus into a temporary working directory so mutated
inputs never dirty the git checkout, sets ASAN_OPTIONS and UBSAN_OPTIONS
matching the `sanitize` preset in CMakePresets.json, enforces time/RSS/timeout
limits, and reports any crash artifacts on failure.

    python3 scripts/run_fuzzers.py --build build/fuzz --seconds 15
"""

from __future__ import annotations

import argparse
from collections.abc import Mapping, Sequence
from dataclasses import dataclass
import os
import platform
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_BUILD_DIR = ROOT / "build" / "fuzz"
DEFAULT_CORPUS_DIR = ROOT / "tests" / "fuzz" / "corpus"
DEFAULT_ARTIFACTS_DIR = DEFAULT_BUILD_DIR / "artifacts"

FUZZER_TARGETS: tuple[str, ...] = (
    "fuzz_gp3_5",
    "fuzz_gpx",
    "fuzz_gp6_8",
    "fuzz_musicxml",
    "fuzz_midi",
    "fuzz_text_tab",
    "fuzz_ghost",
    "fuzz_sfz",
    "fuzz_wav",
    "fuzz_flac",
    "fuzz_nam",
    "fuzz_acp",
    "fuzz_mcp",
)

DEFAULT_SECONDS = 15
DEFAULT_RSS_LIMIT_MB = 2048
DEFAULT_TIMEOUT_SECONDS = 15

# Keep synchronized with CMakePresets.json (`sanitize` test preset).
DEFAULT_ASAN_OPTIONS = (
    "detect_leaks=1:detect_stack_use_after_return=1:"
    "check_initialization_order=1:strict_init_order=1"
)
DEFAULT_UBSAN_OPTIONS = "print_stacktrace=1:halt_on_error=1"


@dataclass(frozen=True)
class FuzzerPlan:
    target: str
    binary: Path
    seed_corpus: Path
    artifacts_dir: Path


@dataclass(frozen=True)
class FuzzerResult:
    target: str
    returncode: int
    artifacts: tuple[Path, ...] = ()

    @property
    def ok(self) -> bool:
        return self.returncode == 0


def executable_suffix(system_name: str | None = None) -> str:
    name = platform.system() if system_name is None else system_name
    return ".exe" if name == "Windows" else ""


def fuzzer_env(base_env: Mapping[str, str] | None = None) -> dict[str, str]:
    """Returns the environment with sanitize-preset ASAN_OPTIONS/UBSAN_OPTIONS."""
    env = dict(os.environ if base_env is None else base_env)
    if not env.get("ASAN_OPTIONS"):
        env["ASAN_OPTIONS"] = DEFAULT_ASAN_OPTIONS
    if not env.get("UBSAN_OPTIONS"):
        env["UBSAN_OPTIONS"] = DEFAULT_UBSAN_OPTIONS
    return env


def discover_plans(
    *,
    build_dir: Path,
    corpus_dir: Path,
    artifacts_dir: Path,
    targets: Sequence[str] | None = None,
    exe_suffix: str | None = None,
) -> list[FuzzerPlan]:
    """Validates and resolves binaries, seed corpora, and artifact folders."""
    selected = list(FUZZER_TARGETS if not targets else targets)
    unknown = [t for t in selected if t not in FUZZER_TARGETS]
    if unknown:
        raise ValueError(f"unknown fuzzer target(s): {', '.join(unknown)}")

    suffix = executable_suffix() if exe_suffix is None else exe_suffix
    bin_dir = build_dir / "bin"
    plans: list[FuzzerPlan] = []
    for target in selected:
        binary = bin_dir / f"{target}{suffix}"
        if not binary.is_file():
            raise FileNotFoundError(f"missing fuzzer binary: {binary}")
        seed_corpus = corpus_dir / target
        if not seed_corpus.is_dir():
            raise FileNotFoundError(f"missing seed corpus directory: {seed_corpus}")
        seeds = [p for p in seed_corpus.iterdir() if p.is_file()]
        if not seeds:
            raise ValueError(f"seed corpus directory is empty: {seed_corpus}")
        plans.append(
            FuzzerPlan(
                target=target,
                binary=binary,
                seed_corpus=seed_corpus,
                artifacts_dir=artifacts_dir / target,
            )
        )
    return plans


def build_command(
    plan: FuzzerPlan,
    work_corpus: Path,
    *,
    seconds: int,
    rss_limit_mb: int,
    timeout: int,
) -> list[str]:
    """Builds the libFuzzer invocation command for `plan`."""
    prefix = plan.artifacts_dir.as_posix().rstrip("/") + "/"
    return [
        str(plan.binary),
        f"-max_total_time={seconds}",
        f"-rss_limit_mb={rss_limit_mb}",
        f"-timeout={timeout}",
        "-print_final_stats=1",
        f"-artifact_prefix={prefix}",
        str(work_corpus),
    ]


def _copy_seeds(seed_corpus: Path, destination: Path) -> int:
    count = 0
    for entry in sorted(seed_corpus.iterdir()):
        if entry.is_file():
            shutil.copy2(entry, destination / entry.name)
            count += 1
    return count


def run_target(
    plan: FuzzerPlan,
    *,
    seconds: int,
    rss_limit_mb: int,
    timeout: int,
    env: Mapping[str, str],
) -> FuzzerResult:
    """Runs one libFuzzer target against a temporary copy of its seed corpus."""
    plan.artifacts_dir.mkdir(parents=True, exist_ok=True)
    before = {p.name for p in plan.artifacts_dir.iterdir() if p.is_file()}
    with tempfile.TemporaryDirectory(prefix=f"ghostnote-{plan.target}-") as tmp:
        work_corpus = Path(tmp) / "corpus"
        work_corpus.mkdir()
        seed_count = _copy_seeds(plan.seed_corpus, work_corpus)
        cmd = build_command(
            plan,
            work_corpus,
            seconds=seconds,
            rss_limit_mb=rss_limit_mb,
            timeout=timeout,
        )
        print(f"[fuzz] {plan.target}: {seed_count} seed(s), {seconds}s budget", flush=True)
        print("$ " + " ".join(cmd), flush=True)
        proc = subprocess.run(cmd, env=dict(env), check=False)

    created = tuple(
        sorted(
            p
            for p in plan.artifacts_dir.iterdir()
            if p.is_file() and p.name not in before
        )
    )
    if proc.returncode != 0:
        artifact_list = ", ".join(str(p) for p in created) if created else "none written"
        print(
            f"[fuzz] FAIL: {plan.target} exited with code {proc.returncode} "
            f"(artifacts: {artifact_list})",
            file=sys.stderr,
            flush=True,
        )
    return FuzzerResult(target=plan.target, returncode=proc.returncode, artifacts=created)


def run_all(
    plans: Sequence[FuzzerPlan],
    *,
    seconds: int,
    rss_limit_mb: int = DEFAULT_RSS_LIMIT_MB,
    timeout: int = DEFAULT_TIMEOUT_SECONDS,
    env: Mapping[str, str] | None = None,
    fail_fast: bool = False,
) -> list[FuzzerResult]:
    """Runs every planned fuzzer target and returns all collected results."""
    resolved_env = fuzzer_env(env)
    results: list[FuzzerResult] = []
    for plan in plans:
        result = run_target(
            plan,
            seconds=seconds,
            rss_limit_mb=rss_limit_mb,
            timeout=timeout,
            env=resolved_env,
        )
        results.append(result)
        if fail_fast and not result.ok:
            break
    return results


def _parse_positive_int(raw: str) -> int:
    try:
        value = int(raw)
    except ValueError as exc:
        raise argparse.ArgumentTypeError(f"expected positive integer, got {raw!r}") from exc
    if value <= 0:
        raise argparse.ArgumentTypeError(f"expected positive integer, got {value}")
    return value


def main(argv: Sequence[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--build",
        type=Path,
        default=DEFAULT_BUILD_DIR,
        help=f"CMake build directory holding bin/fuzz_* (default: {DEFAULT_BUILD_DIR})",
    )
    parser.add_argument(
        "--corpus",
        type=Path,
        default=DEFAULT_CORPUS_DIR,
        help=f"Seed corpus root directory (default: {DEFAULT_CORPUS_DIR})",
    )
    parser.add_argument(
        "--artifacts",
        type=Path,
        default=DEFAULT_ARTIFACTS_DIR,
        help=f"Directory for crash/timeout artifacts (default: {DEFAULT_ARTIFACTS_DIR})",
    )
    parser.add_argument(
        "--seconds",
        type=_parse_positive_int,
        default=DEFAULT_SECONDS,
        help=f"libFuzzer -max_total_time per target in seconds (default: {DEFAULT_SECONDS})",
    )
    parser.add_argument(
        "--rss-limit-mb",
        type=_parse_positive_int,
        default=DEFAULT_RSS_LIMIT_MB,
        help=f"libFuzzer -rss_limit_mb limit (default: {DEFAULT_RSS_LIMIT_MB})",
    )
    parser.add_argument(
        "--timeout",
        type=_parse_positive_int,
        default=DEFAULT_TIMEOUT_SECONDS,
        help=f"libFuzzer -timeout per input in seconds (default: {DEFAULT_TIMEOUT_SECONDS})",
    )
    parser.add_argument(
        "--targets",
        nargs="*",
        help=f"Optional subset of targets (default: all {len(FUZZER_TARGETS)})",
    )
    parser.add_argument(
        "--fail-fast",
        action="store_true",
        help="Stop immediately after the first failing fuzzer target",
    )
    args = parser.parse_args(argv)

    try:
        plans = discover_plans(
            build_dir=args.build,
            corpus_dir=args.corpus,
            artifacts_dir=args.artifacts,
            targets=args.targets,
        )
    except (FileNotFoundError, ValueError) as exc:
        print(f"[fuzz] error: {exc}", file=sys.stderr)
        return 2

    results = run_all(
        plans,
        seconds=args.seconds,
        rss_limit_mb=args.rss_limit_mb,
        timeout=args.timeout,
        fail_fast=args.fail_fast,
    )
    print()
    for result in results:
        tag = "ok  " if result.ok else "FAIL"
        suffix = ""
        if result.artifacts:
            suffix = " -> " + ", ".join(str(p) for p in result.artifacts)
        print(f"[{tag}] {result.target} (exit {result.returncode}){suffix}")
    failed = [r for r in results if not r.ok]
    print(f"fuzz: {len(results) - len(failed)}/{len(results)} target(s) passed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
