# SPDX-License-Identifier: AGPL-3.0-or-later
"""Holds `render-audio --audition` to what it says (ADR-0441): the render of a
song with a rig on a track throughout is the render of the song edited so, byte
for byte, and not the render of the song as it was.

    check_audition_render.py BUILD OUT

Three songs: a track with a rig that the audition replaces (against rig-replace),
a track with none (against rig-load) and a rig played from a snapshot (against
rig-replace and a rig change at the start). Each is rendered without dither so
that the same samples always make the same file.
"""

from __future__ import annotations

import pathlib
import subprocess
import sys

NOTES = ["add-track electric-guitar", "append-measures 2", "note 0 0 6 3 2", "note 0 0 5 2 2",
         "note 0 0 4 0 2", "note 0 1 3 0 1"]


def cli_path(build: pathlib.Path) -> pathlib.Path:
    for name in ("ghostnote-cli.exe", "ghostnote-cli"):
        path = build / "bin" / name
        if path.is_file():
            return path
    raise SystemExit(f"no ghostnote-cli in {build / 'bin'}")


def run(cli: pathlib.Path, *args: str) -> str:
    done = subprocess.run([str(cli), *args], capture_output=True, check=False)
    if done.returncode != 0:
        raise SystemExit(f"ghostnote-cli {' '.join(args)} failed: {done.stderr.decode()}")
    return done.stdout.decode()


def render(cli: pathlib.Path, song: pathlib.Path, wav: pathlib.Path, *extra: str) -> bytes:
    run(cli, "render-audio", str(song), "--out", str(wav), "--force", "--no-dither", "--tail", "0.5",
        *extra)
    return wav.read_bytes()


def edited(cli: pathlib.Path, out: pathlib.Path, name: str, source: pathlib.Path | None,
           *steps: str) -> pathlib.Path:
    target = out / f"cli-audition-{name}.ghost"
    command = ["edit", "--out", str(target)]
    if source is not None:
        command += ["--in", str(source)]
    run(cli, *command, *steps)
    return target


def check(cli: pathlib.Path, out: pathlib.Path, name: str, as_written: pathlib.Path,
          as_edited: pathlib.Path, *audition: str) -> None:
    before = as_written.read_bytes()
    plain = render(cli, as_written, out / f"{name}-plain.wav")
    heard = render(cli, as_written, out / f"{name}-heard.wav", *audition)
    chosen = render(cli, as_edited, out / f"{name}-chosen.wav")
    if as_written.read_bytes() != before:
        raise SystemExit(f"{name}: the song was changed")
    if heard == plain:
        raise SystemExit(f"{name}: the audition sounds as the song as written")
    if heard != chosen:
        raise SystemExit(f"{name}: the audition does not sound as the song edited so "
                         f"({len(heard)} bytes against {len(chosen)})")
    print(f"{name}: equal, {len(heard)} bytes", end="; ")


def main(build: str, out_dir: str) -> None:
    cli = cli_path(pathlib.Path(build))
    out = pathlib.Path(out_dir)
    with_rig = edited(cli, out, "with-rig", None, *NOTES, "rig-load 0 builtin:clean")
    check(cli, out, "replaced", with_rig,
          edited(cli, out, "replaced", with_rig, "rig-replace 0 1 builtin:lead"),
          "--audition", "0", "builtin:lead")
    without = edited(cli, out, "without-rig", None, *NOTES)
    check(cli, out, "loaded", without,
          edited(cli, out, "loaded", without, "rig-load 0 builtin:crunch"),
          "--audition", "0", "builtin:crunch")
    check(cli, out, "snapshot", with_rig,
          edited(cli, out, "snapshot", with_rig, "rig-replace 0 1 builtin:lead",
                 "rig-change 0 0 1 snapshot 0"),
          "--audition", "0", "builtin:lead", "--audition-snapshot", "0")
    print("the audition renders as the song edited so")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
