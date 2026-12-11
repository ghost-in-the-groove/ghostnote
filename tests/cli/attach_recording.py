"""Give a native test score an external audio recording."""
import hashlib
import json
from pathlib import Path
import sys
import zipfile


def attach(score: Path, audio: Path, destination: Path) -> None:
    with zipfile.ZipFile(score) as source, zipfile.ZipFile(destination, "w") as target:
        for member in source.infolist():
            content = source.read(member)
            if member.filename == "song.json":
                song = json.loads(content)
                song["recording"] = {
                    "path": audio.name,
                    "sha256": hashlib.sha256(audio.read_bytes()).hexdigest(),
                    "volume": 0.5,
                    "syncPoints": [{"measure": 0, "seconds": 0}],
                }
                content = json.dumps(song).encode("utf-8")
            target.writestr(member, content)


if __name__ == "__main__":
    attach(*map(Path, sys.argv[1:]))
