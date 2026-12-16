# SPDX-License-Identifier: AGPL-3.0-or-later
"""Writes a song without the files its blocks play.

    without_files.py SONG OUT

Copies SONG to OUT but for its archive's entries under assets/, as a song whose
files were lost (ADR-0447)."""

import sys
import zipfile


def main() -> int:
    source, target = sys.argv[1:]
    with zipfile.ZipFile(source) as song, zipfile.ZipFile(target, "w") as out:
        for entry in song.infolist():
            if not entry.filename.startswith("assets/"):
                out.writestr(entry, song.read(entry))
    return 0


if __name__ == "__main__":
    sys.exit(main())
