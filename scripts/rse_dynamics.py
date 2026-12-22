# SPDX-License-Identifier: AGPL-3.0-or-later
"""Make a local FreePats guitar with dynamics measured on the six dry.gp strokes."""

import argparse
import hashlib
import json
import math
import statistics
import wave
from pathlib import Path

import ghostnote
import rse_compare


def fit(notes, report):
    """Fit one monotonic curve, pooling strings and retaining the loud end of the range."""
    strokes = report["notes"]
    if len(notes) != 6 or len(strokes) != 6 or report["references"] < 3:
        raise ValueError("Expected the six dry.gp notes and at least three reference takes")
    gains = {}
    for i in range(0, 6, 2):
        velocity = notes[i]["velocity"]
        if not isinstance(velocity, int) or not max(gains, default=0) < velocity < 127:
            raise ValueError("Expected three increasing velocities")
        changes = []
        for j in (i, i + 1):
            note = notes[j]
            if (note["key"] != 64 or note["track"] != 0 or note.get("string") != 1 + j % 2
                    or note["velocity"] != velocity or not math.isclose(note["start"], j, abs_tol=0.001)
                    or not math.isclose(note["end"], j + 0.5, abs_tol=0.001)):
                raise ValueError("Use the unmodified dry.gp sequence at 120 bpm")
            change = strokes[j]["delta"].get("level")
            if change is None or not math.isfinite(change) or abs(change) > 60:
                raise ValueError("Missing or unusable level measurement")
            if not 0 <= strokes[j]["referenceSpread"]["level"] <= rse_compare.LIMITS["level"]:
                raise ValueError("Reference levels vary too much between takes")
            changes.append(-change)
        if abs(changes[0] - changes[1]) > 2 * rse_compare.LIMITS["level"]:
            raise ValueError("A shared curve cannot match both strings")
        # This specific FreePats instrument uses the sampler's default square curve.
        gain = (velocity / 127)**2 * 10**(statistics.mean(changes) / 20)
        if gain <= max(gains.values(), default=0):
            raise ValueError("The reference would reverse the dynamics")
        gains[velocity] = gain
    # Reserve room for louder accents. Limit overall boost and report residual
    # differences by rendering the result again, never by trusting the fit.
    scale = max(1.0, max(gains.values()) / 0.8)
    return {v: gain / scale for v, gain in gains.items()}, min(12.0, 20 * math.log10(scale))


def write_instrument(source, destination, curve, volume):
    # Only use the exact CC0 edition packaged with Ghostnote. No vendor files,
    # reference samples, source paths or edits to the installed instrument.
    files = {}
    for name, digest in ghostnote.GUITAR_SFZ_FILES.items():
        local = ghostnote.GUITAR_SFZ_RENAMED.get(name, name)
        data = (source / local).read_bytes()
        if hashlib.sha256(data).hexdigest() != digest:
            raise ValueError(f"Different FreePats edition or changed file: {local}")
        files[local] = data
    text = files.pop("FreePats Clean Guitar.sfz").decode("utf-8")
    settings = [f"volume={volume:.5f}", *(f"amp_velcurve_{v}={gain:.8f}" for v, gain in curve.items())]
    text = text.replace("<global>", "<global>\n " + "\n ".join(settings), 1)
    destination.mkdir(parents=True, exist_ok=False)
    for name, data in files.items():
        path = destination / name
        path.parent.mkdir(exist_ok=True, parents=True)
        path.write_bytes(data)
    result = destination / "FreePats Dynamics.sfz"
    result.write_text(text, encoding="utf-8")
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="directory with the bundled FreePats Clean Guitar.sfz")
    parser.add_argument("destination", type=Path, help="new directory for the adjusted instrument")
    parser.add_argument("sequence", type=Path, help="JSON from sequence dry.gp --notes")
    parser.add_argument("candidate", type=Path, help="dry.gp rendered through the original FreePats SFZ")
    parser.add_argument("references", nargs="+", type=Path, help="repeated WAV references")
    args = parser.parse_args()
    try:
        notes = json.loads(args.sequence.read_text(encoding="utf-8-sig"))["notes"]
        curve, volume = fit(notes, rse_compare.compare(args.references, args.candidate))
        output = write_instrument(args.source, args.destination, curve, volume)
    except (OSError, EOFError, wave.Error, KeyError, TypeError, ValueError) as error:
        parser.error(str(error))
    print(json.dumps(dict(instrument=str(output), volumeDb=volume, curve=curve), indent=2))


if __name__ == "__main__":
    main()
