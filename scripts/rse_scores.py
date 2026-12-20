# SPDX-License-Identifier: AGPL-3.0-or-later
"""Generate original calibration and blind comparison scores outside the corpus."""

import argparse
import json
import runpy
import xml.etree.ElementTree as ET
from pathlib import Path
from types import SimpleNamespace

gp = SimpleNamespace(**runpy.run_path(str(Path(__file__).resolve().parents[1] / "tests/corpus/gp/generate.py")))
Beat, Note, prop = gp.Beat, gp.Note, gp.prop


def pitched(key, *, octave=0, props=(), **kwargs):
    # GP8 can display a fretted MIDI note but export silence without pitch spelling.
    return Note(midi=key, concert=(key, None), articulation=0, **kwargs,
                props=[*props, prop("TransposedPitch", gp.pitch_xml(key + 12 * octave))])


def guitar(stage: str, *, reserved=False, band=False) -> str:
    def note(string, fret, *props):
        return pitched(gp.GUITAR[string] + fret, string=string, fret=fret, octave=1, props=props)

    tracks = [gp.Track("Clean electric", set_type="electricGuitar", set_name="Electric Guitar",
                       program=27, transpose=(0, -1), staves=[{"tuning": gp.GUITAR}])]
    if stage == "dry":
        # At 120 bpm each note has its own one-second comparison window.
        measures = [[Beat("Quarter", [note(5, 0)], dynamic=d), Beat("Quarter"),
                     Beat("Quarter", [note(4, 5)], dynamic=d), Beat("Quarter")]
                    for d in ("P", "MF", "F")]
    else:
        f = 5 if reserved else 2
        bend = (prop("Bended") + prop("BendOriginValue", "<Float>0</Float>")
                + prop("BendDestinationValue", "<Float>100</Float>")
                + prop("BendDestinationOffset", "<Float>60</Float>"))
        measures = [
            [Beat("Eighth", [note(0, f, prop("PalmMuted"))], dynamic="P"),
             Beat("Eighth", [note(0, f, prop("PalmMuted"))], dynamic="F"),
             Beat("Eighth", [note(3, f, prop("HopoOrigin"))]),
             Beat("Eighth", [note(3, f + 2, prop("HopoDestination"))]),
             Beat("Half", [note(4, f, bend), note(5, 0)])],
            [Beat("Quarter", [note(3, f, prop("Slide", "<Flags>1</Flags>"))]),
             Beat("Half", [note(3, f + (4 if reserved else 2))]),
             Beat("Quarter", [note(0, f, prop("Muted"))])],
        ]
        if reserved:
            measures.reverse()
    if band:
        tracks.extend([
            gp.Track("Bass", set_type="electricBass", set_name="Electric Bass", program=33,
                     transpose=(0, -1), staves=[{"tuning": [28, 33, 38, 43]}]),
            gp.Track("Drums", set_type="drumKit", set_name="Drums", program=0, staves=[{}],
                     articulations=[("kickDrum", 36), ("snare", 38), ("hiHat", 42)]),
            gp.Track("Keys", set_type="electricPiano", set_name="Electric Piano", program=4,
                     staves=[{}]),
        ])
    bars = []
    for i, measure in enumerate(measures):
        staves = [("G2", [measure])]
        if band:
            fret = (5 if reserved else 2) + 2 * i
            bass = [Beat("Half", [pitched(28 + fret + k, string=0, fret=fret + k, octave=1)]) for k in (0, 3)]
            kit = [Beat("Quarter", [Note(articulation=j % 2), Note(articulation=2)]) for j in range(4)]
            keys = [Beat("Whole", [pitched(52 + fret + k) for k in (0, 3, 7)])]
            staves.extend([("F4", [bass]), ("Neutral", [kit]), ("G2", [keys])])
        bars.append({"bars": staves})
    return gp.score(info={"Title": f"Reference {stage}", "Copyright": "CC0 1.0"},
                    tempos=[(0, 0, "96 2" if reserved else "120 2", False)],
                    tracks=tracks, master_bars=bars)


def write_scores(root: Path) -> None:
    root.mkdir(parents=True, exist_ok=False)
    cases = []
    for reserved, stages in [(False, ("dry", "phrase", "processed", "band")), (True, ("phrase", "band"))]:
        for stage in stages:
            dest = root / ("reserved" if reserved else "calibration") / f"{stage}.gp"
            dest.parent.mkdir(exist_ok=True)
            data = guitar(stage, reserved=reserved, band=stage == "band")
            dest.write_bytes(gp.gp_file(data))
            tree = ET.fromstring(data)
            cases.append(dict(file=dest.relative_to(root).as_posix(), stage=stage, reserved=reserved,
                              tracks=len(tree.findall("Tracks/Track")), measures=len(tree.findall("MasterBars/MasterBar")),
                              bpm=96 if reserved else 120))
    manifest = dict(revision=2, guitarPro="8.1.4-43", standardBank="2.0.0-9", cases=cases)
    (root / "cases.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path, help="new directory for cases.json and the six scores")
    args = parser.parse_args()
    try:
        write_scores(args.directory)
    except OSError as error:
        parser.error(str(error))
