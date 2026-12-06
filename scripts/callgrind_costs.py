#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Counts executed instructions of deterministic ghostnote-cli workloads
using Valgrind's Callgrind on Linux and checks them against a reviewed baseline
(tests/cli/instruction_counts.json), modeled on tests/cli/reply_bytes.py
(ADR-0234).

Workloads cover:
- importing each format (.gp5, .gpx, .gp, .musicxml, .mxl, .mid, text tab) and
  opening native .ghost;
- laying out pages as SVG (render --svg);
- sequencing (sequence --notes --events);
- rendering audio with the built-in synthesizer and, when available, a SoundFont;
- transposing (edit transpose);
- reading and searching (read, find).

    python3 scripts/callgrind_costs.py --build build/release
    python3 scripts/callgrind_costs.py --build build/release --record
    python3 scripts/callgrind_costs.py --build build/release --verify-repeatability

Exits with 1 when any workload exceeds its baseline beyond the allowed margin,
when baseline workloads are missing/empty, or when repeatability fails.
"""

from __future__ import annotations

import argparse
from collections import defaultdict
from dataclasses import dataclass, field
import json
from pathlib import Path
import re
import shutil
import statistics
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_BASELINE = ROOT / "tests" / "cli" / "instruction_counts.json"
DEFAULT_MARGIN_PERCENT = 2.0
DEFAULT_REPEAT_THRESHOLD_PERCENT = 0.5
DEFAULT_TOP_FUNCTIONS = 20

_COMPRESSED_RE = re.compile(r"^\((\d+)\)(?:\s+(.+))?$")
_ATTR_RE = re.compile(r"^(ob|fl|fi|fe|fn|cob|cfl|cfi|cfn)=(.*)$")
_COST_LINE_START = ("0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "+", "-", "*")


@dataclass
class FunctionCost:
    self_ir: int = 0
    inclusive_ir: int = 0


@dataclass
class CallgrindProfile:
    total_ir: int
    functions: dict[str, FunctionCost] = field(default_factory=dict)


@dataclass(frozen=True)
class Workload:
    name: str
    args: list[str]
    clean_paths: list[Path] = field(default_factory=list)


@dataclass
class WorkloadMeasurement:
    name: str
    runs_ir: list[int]
    instructions: int
    drift_percent: float
    repeating: bool
    top_functions: dict[str, dict[str, int]]


def _resolve_compressed(table: dict[int, str], raw: str) -> str:
    value = raw.strip()
    match = _COMPRESSED_RE.match(value)
    if not match:
        return value
    name_id = int(match.group(1))
    defined = match.group(2)
    if defined is not None:
        table[name_id] = defined
        return defined
    return table.get(name_id, f"({name_id})")


def parse_callgrind(text: str) -> CallgrindProfile:
    """Parses a Callgrind output file and returns total Ir and per-function
    self/inclusive Ir counts."""
    ir_index = 0
    events_seen = False
    num_positions = 1
    summaries: list[int] = []
    totals: int | None = None

    tables: dict[str, dict[int, str]] = {"ob": {}, "fl": {}, "fn": {}}
    current_fn: str | None = None
    pending_callee: str | None = None
    pending_call = False

    self_ir: dict[str, int] = defaultdict(int)
    incl_ir: dict[str, int] = defaultdict(int)

    for raw_line in text.splitlines():
        line = raw_line.strip()
        if not line or line.startswith("#"):
            continue

        if line.startswith("events:"):
            events = line.split(":", 1)[1].split()
            if "Ir" not in events:
                raise ValueError(f"Callgrind profile has no 'Ir' event: {events}")
            ir_index = events.index("Ir")
            events_seen = True
            continue

        if line.startswith("positions:"):
            positions = line.split(":", 1)[1].split()
            if positions:
                num_positions = len(positions)
            continue

        if line.startswith("part:"):
            current_fn = None
            pending_callee = None
            pending_call = False
            continue

        if line.startswith("summary:"):
            vals = line.split(":", 1)[1].split()
            if len(vals) > ir_index:
                summaries.append(int(vals[ir_index]))
            continue

        if line.startswith("totals:"):
            vals = line.split(":", 1)[1].split()
            if len(vals) > ir_index:
                totals = int(vals[ir_index])
            continue

        attr_match = _ATTR_RE.match(line)
        if attr_match:
            kind, value = attr_match.groups()
            if kind in ("ob", "cob"):
                _resolve_compressed(tables["ob"], value)
            elif kind in ("fl", "fi", "fe", "cfl", "cfi"):
                _resolve_compressed(tables["fl"], value)
            elif kind == "fn":
                current_fn = _resolve_compressed(tables["fn"], value)
                pending_callee = None
                pending_call = False
            elif kind == "cfn":
                pending_callee = _resolve_compressed(tables["fn"], value)
            continue

        if line.startswith("calls="):
            pending_call = True
            continue

        if line[0] in _COST_LINE_START and ":" not in line and "=" not in line:
            tokens = line.split()
            if len(tokens) <= num_positions:
                continue
            cost_tokens = tokens[num_positions:]
            cost = int(cost_tokens[ir_index]) if len(cost_tokens) > ir_index else 0
            if current_fn is not None:
                if pending_call:
                    if pending_callee != current_fn:
                        incl_ir[current_fn] += cost
                    pending_call = False
                    pending_callee = None
                else:
                    self_ir[current_fn] += cost
                    incl_ir[current_fn] += cost
            continue

    if not events_seen and not summaries and totals is None and not self_ir:
        raise ValueError("Empty or invalid Callgrind output")

    total_ir = totals if totals is not None else (sum(summaries) if summaries else sum(self_ir.values()))
    all_fns = set(self_ir) | set(incl_ir)
    functions = {
        fn: FunctionCost(
            self_ir=self_ir[fn],
            inclusive_ir=min(incl_ir[fn], total_ir) if total_ir > 0 else incl_ir[fn],
        )
        for fn in all_fns
    }
    return CallgrindProfile(total_ir=total_ir, functions=functions)


def extract_top_functions(profile: CallgrindProfile, limit: int = DEFAULT_TOP_FUNCTIONS) -> dict[str, dict[str, int]]:
    """Selects top functions by inclusive and self Ir for regression blame."""
    by_incl = sorted(
        profile.functions.items(),
        key=lambda item: (item[1].inclusive_ir, item[1].self_ir, item[0]),
        reverse=True,
    )[:limit]
    by_self = sorted(
        profile.functions.items(),
        key=lambda item: (item[1].self_ir, item[1].inclusive_ir, item[0]),
        reverse=True,
    )[:limit]
    chosen: dict[str, FunctionCost] = {}
    for fn, cost in by_incl + by_self:
        chosen[fn] = cost
    ordered = sorted(
        chosen.items(),
        key=lambda item: (item[1].inclusive_ir, item[1].self_ir, item[0]),
        reverse=True,
    )
    return {
        fn: {"self": cost.self_ir, "inclusive": cost.inclusive_ir}
        for fn, cost in ordered
    }


def compute_drift_percent(counts: list[int]) -> float:
    if len(counts) < 2:
        return 0.0
    low = min(counts)
    high = max(counts)
    if low == 0:
        return 0.0 if high == 0 else 100.0
    return (high - low) / low * 100.0


def evaluate_repeatability(
    name: str,
    profiles: list[CallgrindProfile],
    repeat_threshold_percent: float,
    top_n: int = DEFAULT_TOP_FUNCTIONS,
) -> WorkloadMeasurement:
    """Aggregates repeated Callgrind runs and evaluates repeatability."""
    if not profiles:
        raise ValueError(f"{name}: no Callgrind runs to evaluate")
    counts = [p.total_ir for p in profiles]
    median_ir = int(round(statistics.median(counts)))
    drift = compute_drift_percent(counts)
    repeating = drift <= repeat_threshold_percent
    representative = min(profiles, key=lambda p: abs(p.total_ir - median_ir))
    return WorkloadMeasurement(
        name=name,
        runs_ir=counts,
        instructions=median_ir,
        drift_percent=round(drift, 6),
        repeating=repeating,
        top_functions=extract_top_functions(representative, limit=top_n),
    )


def cli_binary_path(build: Path) -> Path:
    for name in ("ghostnote-cli", "ghostnote-cli.exe"):
        candidate = build / "bin" / name
        if candidate.is_file():
            return candidate
    raise FileNotFoundError(f"ghostnote-cli not found in {build / 'bin'}")


def resolve_soundfont(build: Path, explicit: Path | None, work_dir: Path) -> Path | None:
    """Resolves a SoundFont path: explicit path, generated test SoundFont, or
    downloaded SoundFont if present."""
    if explicit is not None:
        if not explicit.is_file():
            raise FileNotFoundError(f"SoundFont not found: {explicit}")
        return explicit
    for name in ("ghostnote_make_test_soundfont", "ghostnote_make_test_soundfont.exe"):
        maker = build / "bin" / name
        if maker.is_file():
            sf_path = work_dir / "test-soundfont.sf2"
            done = subprocess.run([str(maker), str(sf_path)], capture_output=True, text=True, check=False)
            if done.returncode != 0 or not sf_path.is_file():
                raise RuntimeError(f"{maker} failed ({done.returncode}): {done.stdout}{done.stderr}")
            return sf_path
    downloads = sorted((ROOT / "build" / "downloads" / "soundfont").glob("*.sf[23]"))
    return downloads[0] if downloads else None


def _run_checked(cmd: list[str], cwd: Path = ROOT) -> None:
    done = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True, errors="replace", check=False)
    if done.returncode != 0:
        raise RuntimeError(
            f"command failed ({done.returncode}): {' '.join(cmd)}\n"
            f"stdout:\n{done.stdout}\nstderr:\n{done.stderr}"
        )


def prepare_workloads(cli: Path, work_dir: Path, soundfont: Path | None) -> list[Workload]:
    """Creates deterministic song inputs and returns the workload list."""
    work_dir.mkdir(parents=True, exist_ok=True)
    song = work_dir / "song.ghost"
    steps = [
        "add-track electric-guitar",
        "add-track electric-bass",
        "add-track electric-guitar",
        "add-track drum-kit",
        "append-measures 1",
        "write 0 0 8 6:0/pm 6:0/pm 6:3 6:5 5:2/h 5:3 4:2 3:2/b=bend:200",
        "write 1 0 8 4:0 4:0 4:3 4:5 3:2 3:3 2:2 2:2",
        "write 2 0 4 3:2+2:3+1:2 r 3:4+2:5+1:4 r",
        "write 3 0 8 d42+d36 d42 d42+d38 d42 d42+d36 d42 d42+d38 d42",
    ]
    count = 1
    while count < 32:
        steps += [f"copy 0 {count}", f"paste {count} insert"]
        count *= 2
    _run_checked([str(cli), "edit", "--out", str(song), *steps])

    song_mxl = work_dir / "song.mxl"
    _run_checked([str(cli), "export", str(song), str(song_mxl), "--force"])

    render_dir = work_dir / "render"
    render_dir.mkdir(parents=True, exist_ok=True)
    svg_out = render_dir / "page.svg"
    synth_wav = work_dir / "synth.wav"
    sf_wav = work_dir / "soundfont.wav"
    transposed_ghost = work_dir / "transposed.ghost"

    corpus = ROOT / "tests" / "corpus"
    workloads = [
        Workload("import-gp5", ["import", str(corpus / "gp" / "techniques.gp5")]),
        Workload("import-gpx", ["import", str(corpus / "gp" / "duet.gpx")]),
        Workload("import-gp", ["import", str(corpus / "gp" / "guitar-techniques.gp")]),
        Workload("import-musicxml", ["import", str(corpus / "musicxml" / "guitar-tab.musicxml")]),
        Workload("import-mxl", ["import", str(song_mxl)]),
        Workload("import-midi", ["import", str(corpus / "midi" / "band-format0.mid")]),
        Workload("import-text", ["import", str(corpus / "text" / "guitar-and-bass.txt")]),
        Workload("open-ghost", ["dump", str(song)]),
        Workload(
            "render-svg",
            ["render", str(song), "--tracks", "all", "--layout", "page", "--svg", str(svg_out)],
            clean_paths=[render_dir],
        ),
        Workload("sequence", ["sequence", str(song), "--notes", "--events"]),
        Workload(
            "render-audio-synth",
            ["render-audio", str(song), "--measures", "1", "4", "--tail", "0.2", "--no-dither", "--out", str(synth_wav)],
            clean_paths=[synth_wav],
        ),
        Workload(
            "edit-transpose",
            ["edit", "--in", str(song), "--out", str(transposed_ghost), "transpose 2"],
            clean_paths=[transposed_ghost],
        ),
        Workload("read", ["read", str(song), "--max-bytes", "32768"]),
        Workload("find", ["find", str(song), "--notes", "6:0", "--max-bytes", "32768"]),
    ]
    if soundfont is not None:
        workloads.insert(
            11,
            Workload(
                "render-audio-soundfont",
                [
                    "render-audio",
                    str(song),
                    "--measures",
                    "1",
                    "4",
                    "--tail",
                    "0.2",
                    "--no-dither",
                    "--soundfont",
                    str(soundfont),
                    "--out",
                    str(sf_wav),
                ],
                clean_paths=[sf_wav],
            ),
        )
    return workloads


def has_setarch_no_aslr() -> bool:
    if shutil.which("setarch") is None:
        return False
    probe = subprocess.run(["setarch", "-R", "true"], capture_output=True, check=False)
    return probe.returncode == 0


def _clean_workload_outputs(paths: list[Path]) -> None:
    for path in paths:
        if path.is_dir():
            for child in path.iterdir():
                if child.is_dir():
                    shutil.rmtree(child)
                else:
                    child.unlink()
        elif path.exists():
            path.unlink()


def run_callgrind_workload(
    cli: Path,
    workload: Workload,
    cg_out: Path,
    *,
    use_setarch: bool,
) -> CallgrindProfile:
    """Executes one workload under Callgrind and parses its profile."""
    _clean_workload_outputs(workload.clean_paths)
    if cg_out.exists():
        cg_out.unlink()

    cmd = [
        "valgrind",
        "--tool=callgrind",
        f"--callgrind-out-file={cg_out}",
        "--dump-instr=no",
        "--collect-jumps=no",
        str(cli),
        *workload.args,
    ]
    if use_setarch:
        cmd = ["setarch", "-R", *cmd]

    done = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True, errors="replace", check=False)
    if done.returncode != 0:
        raise RuntimeError(
            f"workload '{workload.name}' failed under Callgrind ({done.returncode}):\n"
            f"cmd: {' '.join(cmd)}\nstdout:\n{done.stdout}\nstderr:\n{done.stderr}"
        )
    if not cg_out.is_file():
        raise RuntimeError(f"Callgrind output missing for '{workload.name}': {cg_out}")
    return parse_callgrind(cg_out.read_text(encoding="utf-8", errors="replace"))


def blame_functions(
    current_top: dict[str, dict[str, int]],
    baseline_top: dict[str, dict[str, int]],
    limit: int = 8,
) -> list[str]:
    """Returns formatted lines naming the functions whose instruction counts rose most."""
    deltas: list[tuple[int, int, str, int, int, int, int, bool]] = []
    for fn, counts in current_top.items():
        cur_self = counts["self"]
        cur_incl = counts["inclusive"]
        prev = baseline_top.get(fn)
        is_new = prev is None
        base_self = prev["self"] if prev is not None else 0
        base_incl = prev["inclusive"] if prev is not None else 0
        d_self = cur_self - base_self
        d_incl = cur_incl - base_incl
        if d_self > 0 or d_incl > 0:
            deltas.append((max(d_self, d_incl), d_self, fn, base_self, cur_self, base_incl, cur_incl, is_new))

    deltas.sort(key=lambda row: (row[0], row[1], row[2]), reverse=True)
    lines: list[str] = []
    for _, d_self, fn, b_self, c_self, b_incl, c_incl, is_new in deltas[:limit]:
        d_incl = c_incl - b_incl
        tag = " [new]" if is_new else ""
        lines.append(
            f"    {d_incl:+,} incl ({b_incl:,} -> {c_incl:,}), "
            f"{d_self:+,} self ({b_self:,} -> {c_self:,}){tag}: {fn}"
        )
    if not lines:
        fallback = sorted(
            current_top.items(),
            key=lambda item: (item[1]["inclusive"], item[1]["self"], item[0]),
            reverse=True,
        )[:limit]
        for fn, counts in fallback:
            lines.append(f"    {counts['inclusive']:,} incl, {counts['self']:,} self: {fn}")
    return lines


def compare_with_baseline(
    measurements: list[WorkloadMeasurement],
    baseline: dict,
    *,
    margin_override: float | None = None,
    allow_missing_baseline_workloads: bool = False,
) -> tuple[bool, list[str]]:
    """Compares measured workloads against a reviewed baseline dictionary."""
    base_workloads: dict = baseline.get("workloads", {})
    default_margin = (
        margin_override
        if margin_override is not None
        else float(baseline.get("margin_percent", DEFAULT_MARGIN_PERCENT))
    )

    lines: list[str] = []
    failures: list[str] = []
    measured_names = {m.name for m in measurements}

    for m in measurements:
        entry = base_workloads.get(m.name)
        if entry is None:
            msg = f"FAIL {m.name}: {m.instructions:,} Ir (no baseline in instruction_counts.json; run --record)"
            lines.append(msg)
            failures.append(msg)
            continue

        base_ir = int(entry["instructions"])
        margin_pct = (
            margin_override
            if margin_override is not None
            else float(entry.get("margin_percent", default_margin))
        )
        ceiling = int(base_ir * (1.0 + margin_pct / 100.0))
        delta_ir = m.instructions - base_ir
        delta_pct = (delta_ir / base_ir * 100.0) if base_ir > 0 else 0.0
        drift_note = f", repeat drift {m.drift_percent:.3f}%" if len(m.runs_ir) > 1 else ""

        if m.instructions > ceiling:
            header = (
                f"FAIL {m.name}: {m.instructions:,} Ir vs baseline {base_ir:,} Ir "
                f"({delta_ir:+,}, {delta_pct:+.2f}%, limit +{margin_pct:.2f}% -> {ceiling:,}{drift_note})"
            )
            lines.append(header)
            lines.extend(blame_functions(m.top_functions, entry.get("top_functions", {})))
            failures.append(header)
        else:
            lines.append(
                f"OK   {m.name}: {m.instructions:,} Ir vs baseline {base_ir:,} Ir "
                f"({delta_pct:+.2f}%, limit +{margin_pct:.2f}%{drift_note})"
            )

    if not allow_missing_baseline_workloads:
        for name in base_workloads:
            if name not in measured_names:
                msg = f"FAIL {name}: present in baseline but not measured"
                lines.append(msg)
                failures.append(msg)

    return (len(failures) == 0), lines


def build_baseline_payload(
    measurements: list[WorkloadMeasurement],
    *,
    margin_percent: float,
    repeat_threshold_percent: float,
) -> tuple[dict, list[str]]:
    """Builds the JSON baseline payload, holding only workloads that repeated."""
    workloads_json: dict[str, dict] = {}
    excluded: list[str] = []
    for m in measurements:
        if not m.repeating:
            excluded.append(m.name)
            continue
        workloads_json[m.name] = {
            "instructions": m.instructions,
            "repeat_drift_percent": m.drift_percent,
            "top_functions": m.top_functions,
        }
    payload = {
        "margin_percent": margin_percent,
        "repeat_threshold_percent": repeat_threshold_percent,
        "workloads": workloads_json,
    }
    return payload, excluded


def format_baseline_json(payload: dict) -> str:
    return json.dumps(payload, indent=2) + "\n"


def load_baseline(path: Path) -> dict:
    if not path.is_file():
        return {"margin_percent": DEFAULT_MARGIN_PERCENT, "repeat_threshold_percent": DEFAULT_REPEAT_THRESHOLD_PERCENT, "workloads": {}}
    return json.loads(path.read_text(encoding="utf-8"))


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--build", type=Path, default=ROOT / "build" / "release",
                        help="Build directory containing bin/ghostnote-cli (default: build/release)")
    parser.add_argument("--baseline", type=Path, default=DEFAULT_BASELINE,
                        help="Path to instruction_counts.json")
    parser.add_argument("--out", type=Path, default=None,
                        help="Working directory for generated inputs and Callgrind outputs")
    parser.add_argument("--soundfont", type=Path, default=None,
                        help="Optional SoundFont (.sf2/.sf3) for the SoundFont render-audio workload")
    parser.add_argument("--margin-percent", type=float, default=None,
                        help=f"Allowed instruction-count increase in percent (default: baseline or {DEFAULT_MARGIN_PERCENT}%%)")
    parser.add_argument("--repeat", type=int, default=None,
                        help="Runs per workload (default: 1 for check, 2 for --record / --verify-repeatability)")
    parser.add_argument("--repeat-threshold-percent", type=float, default=None,
                        help=f"Max allowed drift %% between repeat runs (default: baseline or {DEFAULT_REPEAT_THRESHOLD_PERCENT}%%)")
    parser.add_argument("--top", type=int, default=DEFAULT_TOP_FUNCTIONS,
                        help=f"Top functions stored per workload (default: {DEFAULT_TOP_FUNCTIONS})")
    parser.add_argument("--only", default=None,
                        help="Run only workloads whose name contains this substring")
    parser.add_argument("--record", action="store_true",
                        help="Measure twice, check repeatability, print JSON and write baseline file")
    parser.add_argument("--verify-repeatability", action="store_true",
                        help="Run each workload twice and fail if any workload exceeds repeatability threshold")
    parser.add_argument("--strict-repeatability", action="store_true",
                        help="In --record mode, fail if any workload is unstable instead of excluding it")
    args = parser.parse_args(argv)

    if shutil.which("valgrind") is None:
        print("FAIL: valgrind was not found on PATH (Callgrind requires Linux Valgrind)", file=sys.stderr)
        return 1

    baseline = load_baseline(args.baseline)
    baseline_empty = not baseline.get("workloads")
    margin_percent = (
        args.margin_percent
        if args.margin_percent is not None
        else float(baseline.get("margin_percent", DEFAULT_MARGIN_PERCENT))
    )
    repeat_threshold = (
        args.repeat_threshold_percent
        if args.repeat_threshold_percent is not None
        else float(baseline.get("repeat_threshold_percent", DEFAULT_REPEAT_THRESHOLD_PERCENT))
    )
    repeats = args.repeat if args.repeat is not None else (2 if (args.record or args.verify_repeatability or baseline_empty) else 1)
    if repeats < 1:
        print("FAIL: --repeat must be >= 1", file=sys.stderr)
        return 2
    if (args.record or args.verify_repeatability) and repeats < 2:
        print("FAIL: --record and --verify-repeatability require --repeat >= 2", file=sys.stderr)
        return 2

    cli = cli_binary_path(args.build.resolve())
    use_setarch = has_setarch_no_aslr()

    temp_dir: tempfile.TemporaryDirectory[str] | None = None
    if args.out is None:
        temp_dir = tempfile.TemporaryDirectory(prefix="ghostnote-callgrind-")
        work_dir = Path(temp_dir.name)
    else:
        work_dir = args.out.resolve()
        work_dir.mkdir(parents=True, exist_ok=True)

    try:
        soundfont = resolve_soundfont(args.build.resolve(), args.soundfont, work_dir)
        workloads = prepare_workloads(cli, work_dir, soundfont)
        if args.only:
            workloads = [w for w in workloads if args.only in w.name]
        if not workloads:
            print("FAIL: no workloads selected", file=sys.stderr)
            return 1

        print(f"callgrind_costs: {len(workloads)} workload(s), repeat={repeats}, setarch={use_setarch}")
        measurements: list[WorkloadMeasurement] = []
        for w in workloads:
            profiles: list[CallgrindProfile] = []
            for run_idx in range(repeats):
                cg_out = work_dir / f"{w.name}.run{run_idx + 1}.callgrind"
                profiles.append(run_callgrind_workload(cli, w, cg_out, use_setarch=use_setarch))
            m = evaluate_repeatability(w.name, profiles, repeat_threshold, top_n=args.top)
            measurements.append(m)
            if repeats > 1:
                status = "REPEATS" if m.repeating else "UNSTABLE"
                runs_str = ", ".join(f"{c:,}" for c in m.runs_ir)
                print(
                    f"[{status:8s}] {m.name}: [{runs_str}] -> {m.instructions:,} Ir "
                    f"(drift {m.drift_percent:.4f}%, threshold {repeat_threshold:.2f}%)"
                )

        if args.verify_repeatability:
            unstable = [m.name for m in measurements if not m.repeating]
            if unstable:
                print(f"FAIL: non-repeating workload(s): {', '.join(unstable)}")
                return 1
            print("OK: all workloads repeated within threshold")
            return 0

        if args.record or baseline_empty:
            payload, excluded = build_baseline_payload(
                measurements,
                margin_percent=margin_percent,
                repeat_threshold_percent=repeat_threshold,
            )
            rendered_json = format_baseline_json(payload)
            if excluded:
                print(f"WARN: excluded non-repeating workload(s): {', '.join(excluded)}")
            print("--- BEGIN CALLGRIND BASELINE JSON ---")
            sys.stdout.write(rendered_json)
            print("--- END CALLGRIND BASELINE JSON ---")

            if args.record:
                if excluded and args.strict_repeatability:
                    print("FAIL: --strict-repeatability set and unstable workloads were found")
                    return 1
                if not payload["workloads"]:
                    print("FAIL: no repeatable workloads to record")
                    return 1
                args.baseline.parent.mkdir(parents=True, exist_ok=True)
                args.baseline.write_text(rendered_json, encoding="utf-8", newline="\n")
                print(f"Wrote {len(payload['workloads'])} workload(s) to {args.baseline}")
                return 0

            print(
                f"FAIL: {args.baseline} has no recorded workloads; copy the JSON above into "
                f"{args.baseline} (or run with --record) and commit it."
            )
            return 1

        if repeats > 1:
            unstable = [m.name for m in measurements if not m.repeating]
            if unstable:
                print(f"FAIL: non-repeating workload(s): {', '.join(unstable)}")
                return 1

        passed, report_lines = compare_with_baseline(
            measurements,
            baseline,
            margin_override=args.margin_percent,
            allow_missing_baseline_workloads=bool(args.only),
        )
        for line in report_lines:
            print(line)
        return 0 if passed else 1
    finally:
        if temp_dir is not None:
            temp_dir.cleanup()


if __name__ == "__main__":
    sys.exit(main())
