# SPDX-License-Identifier: AGPL-3.0-or-later
"""How much of a folder of sampled instruments Ghostnote plays as written.

Runs `ghostnote-cli --json sfz --no-samples` on every .sfz file under the
folders given (with `--samples`, reading the samples too) and
prints one row per instrument (its regions, those played whole, the opcodes
not played that reach the most regions) and the totals over all of them
(ADR-0473). The libraries stay where they are: nothing is copied or kept but
the counts. With `--samples` it reads every sample, as heavy as a benchmark:
run that through the shared build slot.

    py scripts/library_sweep.py D:/libraries/sfz
    py scripts/library_sweep.py --json --top 10 D:/libraries/sfz > sweep.json
"""

from __future__ import annotations

import argparse
import json
import re
import subprocess
import sys
from collections.abc import Callable, Iterable
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
EXTENSIONS = (".sfz",)
INCLUDE = re.compile(r'#include\s+"([^"]+)"')

# The report of one instrument as `ghostnote-cli --json sfz` writes it, or an
# error: {"error": "..."}.
Report = dict
Runner = Callable[[Path], Report]


def default_cli() -> Path:
    """The dev build's ghostnote-cli."""
    name = "ghostnote-cli.exe" if sys.platform == "win32" else "ghostnote-cli"
    return ROOT / "build" / "dev" / "bin" / name


def included_by(path: Path) -> set[Path]:
    """The files `path` names in its `#include` lines that exist, found from its
    own folder or a folder above it, as libraries write them."""
    try:
        text = path.read_text(encoding="utf-8", errors="replace")
    except OSError:
        return set()
    found = set()
    for name in INCLUDE.findall(text):
        relative = Path(name.replace("\\", "/"))
        for folder in [path.parent, *list(path.parents)[:2]]:
            candidate = folder / relative
            if candidate.is_file():
                found.add(candidate.resolve())
                break
    return found


def find_instruments(folders: Iterable[Path]) -> list[Path]:
    """Every instrument file under `folders`, sorted, each once. A file another
    one includes is a part of that instrument, not one of its own."""
    found: set[Path] = set()
    for folder in folders:
        if folder.is_file():
            candidates: Iterable[Path] = [folder]
        else:
            candidates = folder.rglob("*")
        for path in candidates:
            if path.is_file() and path.suffix.lower() in EXTENSIONS:
                found.add(path.resolve())
    parts: set[Path] = set()
    for path in found:
        parts |= included_by(path) - {path}
    return sorted(found - parts)


def cli_runner(cli: Path, samples: bool = False, timeout: float = 600.0) -> Runner:
    """Reads an instrument with `cli`, its samples too when `samples`; a
    failure becomes {"error": ...}."""
    command = [str(cli), "--json", "sfz"] + ([] if samples else ["--no-samples"])

    def run(path: Path) -> Report:
        try:
            done = subprocess.run([*command, str(path)], capture_output=True,
                                  text=True, encoding="utf-8", errors="replace",
                                  timeout=timeout, check=False)
        except subprocess.TimeoutExpired:
            return {"error": f"no answer in {timeout:.0f} s"}
        if done.returncode != 0:
            lines = (done.stderr or done.stdout).strip().splitlines()
            return {"error": lines[-1] if lines else f"exit {done.returncode}"}
        try:
            return json.loads(done.stdout)
        except json.JSONDecodeError as error:
            return {"error": f"not JSON: {error}"}

    return run


def instrument_row(name: str, report: Report, top: int) -> dict:
    """One instrument's row: its counts and its `top` opcodes not played."""
    if "error" in report:
        return {"file": name, "error": report["error"]}
    written = report["asWritten"]
    return {
        "file": name,
        "regions": written["regions"],
        "playedWhole": written["playedWhole"],
        "sampleBytes": report.get("sampleBytes", 0),
        "missingSamples": len(report.get("missingSamples", [])),
        "notPlayed": written["notPlayed"][:top],
        "idle": written["idle"][:top],
    }


def totals(reports: Iterable[Report], top: int) -> dict:
    """The sums over every instrument read, and the opcodes not played that
    reach the most regions across all of them."""
    count = failed = regions = whole = sample_bytes = 0
    not_played: dict[str, int] = {}
    idle: dict[str, int] = {}
    for report in reports:
        count += 1
        if "error" in report:
            failed += 1
            continue
        written = report["asWritten"]
        regions += written["regions"]
        whole += written["playedWhole"]
        sample_bytes += report.get("sampleBytes", 0)
        for key, counts in (("notPlayed", not_played), ("idle", idle)):
            for opcode in written[key]:
                counts[opcode["opcode"]] = counts.get(opcode["opcode"], 0) + opcode["regions"]
    return {
        "instruments": count,
        "failed": failed,
        "regions": regions,
        "playedWhole": whole,
        "percent": round(100.0 * whole / regions, 1) if regions else None,
        "sampleBytes": sample_bytes,
        "notPlayed": ranked(not_played, top),
        "idle": ranked(idle, top),
    }


def ranked(counts: dict[str, int], top: int) -> list[dict]:
    """The `top` opcodes that reach the most regions, then by name."""
    order = sorted(counts.items(), key=lambda item: (-item[1], item[0]))
    return [{"opcode": name, "regions": n} for name, n in order[:top]]


def sweep(folders: Iterable[Path], run: Runner, top: int = 5) -> dict:
    """Reads every instrument under `folders` with `run`; names are relative to
    the folder they were found in when there is one folder."""
    folders = list(folders)
    paths = find_instruments(folders)
    base = folders[0].resolve() if len(folders) == 1 and folders[0].is_dir() else None
    reports = []
    rows = []
    for path in paths:
        report = run(path)
        reports.append(report)
        name = path.relative_to(base).as_posix() if base else path.as_posix()
        rows.append(instrument_row(name, report, top))
    return {"instruments": rows, "totals": totals(reports, top)}


def opcode_list(opcodes: list[dict]) -> str:
    return ", ".join(f"{o['opcode']} ({o['regions']})" for o in opcodes)


def text(result: dict) -> str:
    """The result as a table for a person."""
    lines = []
    for row in result["instruments"]:
        if "error" in row:
            lines.append(f"{row['file']}: failed: {row['error']}")
            continue
        regions, whole = row["regions"], row["playedWhole"]
        share = f"{100.0 * whole / regions:.0f} %" if regions else "-"
        line = f"{row['file']}: {whole} of {regions} regions played whole ({share})"
        if row["sampleBytes"]:
            line += f", {row['sampleBytes'] / 1e6:.1f} MB of samples"
        if row["missingSamples"]:
            line += f", {row['missingSamples']} samples missing"
        lines.append(line)
        if row["notPlayed"]:
            lines.append(f"  not played: {opcode_list(row['notPlayed'])}")
        if row["idle"]:
            lines.append(f"  idle: {opcode_list(row['idle'])}")
    total = result["totals"]
    percent = "-" if total["percent"] is None else f"{total['percent']} %"
    line = (f"Total: {total['instruments']} instruments ({total['failed']} failed), "
            f"{total['playedWhole']} of {total['regions']} regions played whole ({percent})")
    if total["sampleBytes"]:
        line += f", {total['sampleBytes'] / 1e6:.1f} MB of samples"
    lines.append(line)
    if total["notPlayed"]:
        lines.append(f"  not played: {opcode_list(total['notPlayed'])}")
    if total["idle"]:
        lines.append(f"  idle: {opcode_list(total['idle'])}")
    return "\n".join(lines) + "\n"


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("folders", nargs="+", type=Path, help="folders or instrument files")
    parser.add_argument("--cli", type=Path, default=default_cli(), help="the ghostnote-cli to run")
    parser.add_argument("--top", type=int, default=5, help="opcodes not played to name per row")
    parser.add_argument("--json", action="store_true", help="print JSON instead of a table")
    parser.add_argument("--samples", action="store_true",
                        help="read every sample too, for its size (slow: use the build slot)")
    args = parser.parse_args(argv)
    if not args.cli.is_file():
        print(f"no ghostnote-cli at {args.cli}: build it or pass --cli", file=sys.stderr)
        return 2
    missing = [str(folder) for folder in args.folders if not folder.exists()]
    if missing:
        print(f"not found: {', '.join(missing)}", file=sys.stderr)
        return 2
    result = sweep(args.folders, cli_runner(args.cli, args.samples), max(0, args.top))
    if args.json:
        print(json.dumps(result, indent=1))
    else:
        sys.stdout.write(text(result))
    return 1 if result["totals"]["instruments"] == 0 else 0


if __name__ == "__main__":
    sys.exit(main())
