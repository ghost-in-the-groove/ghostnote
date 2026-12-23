# SPDX-License-Identifier: AGPL-3.0-or-later
"""Holds a song whose rig misses its files to what ADR-0447 says it sounds like.

    check_missing_render.py BUILD OUT TESTS

TESTS is the tests' folder. A guitar plays through a capture and a cabinet of
one impulse response, with levels of their own. Without its files the song
renders as with both blocks switched off, byte for byte; saved and opened again,
the same; and with the files found, as it did when it had them. Rendered without
dither so that the same samples always make the same file.
"""

from __future__ import annotations

import pathlib
import sys

from check_audition_render import NOTES, cli_path, run
from without_files import copy_without_files


def main(build: str, out_dir: str, tests_dir: str) -> None:
    cli = cli_path(pathlib.Path(build))
    out = pathlib.Path(out_dir)
    tests = pathlib.Path(tests_dir)
    capture = tests / "cli" / "fixtures" / "two-size.nam"
    response = tests / "fuzz" / "corpus" / "fuzz_wav" / "pcm16_mono.wav"

    def song(name: str) -> pathlib.Path:
        return out / f"cli-missing-{name}.ghost"

    def edit(name: str, source: str | None, *steps: str) -> None:
        given = [] if source is None else ["--in", str(song(source))]
        run(cli, "edit", "--out", str(song(name)), *given, *steps)

    def render(name: str) -> bytes:
        wav = out / f"cli-missing-{name}.wav"
        run(cli, "render-audio", str(song(name)), "--out", str(wav), "--force", "--no-dither",
            "--tail", "0.5")
        return wav.read_bytes()

    edit("whole", None, *NOTES, "rig-add 0 Amp", "block-add 0 1 capture",
         "block-set 0 1 1 input 6", "block-set 0 1 1 level -9",
         f"block-file 0 1 1 1 {capture.as_posix()}", "block-add 0 1 cabinet",
         "block-set 0 1 2 level -5",
         f"block-file 0 1 2 1 {response.as_posix()}")
    edit("off", "whole", "block-bypass 0 1 1 on", "block-bypass 0 1 2 on")
    copy_without_files(song("whole"), song("lost"))
    edit("saved", "lost", "rename-track 0 Guitar", "undo")
    edit("found", "saved", f"file-find {capture.as_posix()}", f"file-find {response.as_posix()}")

    whole = render("whole")
    lost = render("lost")
    if whole == lost:
        raise SystemExit("the song sounds the same without its files")
    for name, wanted in (("off", lost), ("saved", lost), ("found", whole)):
        if render(name) != wanted:
            raise SystemExit(f"{name}: another sound than it should have")
    print("a song without its files sounds as with those blocks off, and as it was once found")


if __name__ == "__main__":
    main(*sys.argv[1:])
