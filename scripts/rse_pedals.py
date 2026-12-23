# SPDX-License-Identifier: AGPL-3.0-or-later
"""Fit an amp, overdrive or tremolo to six isolated notes and save an editable local rig."""

import argparse
import json
import math
import statistics
import subprocess
import sys
import wave
from pathlib import Path

import ghostnote
import rse_effects


def modulation(samples):
    """Estimate rate from the envelope ratio, independent of the oscillator's phase."""
    mean = statistics.mean(x for _, x in samples)
    centred = [(t, x - mean) for t, x in samples]
    energy = sum(x*x for _, x in centred)
    if mean <= 0 or energy < len(samples) * (0.01 * mean)**2:
        raise ValueError("No measurable tremolo")

    def power(hz):
        w = math.tau * hz
        a = sum(x * math.sin(w*t) for t, x in centred)
        b = sum(x * math.cos(w*t) for t, x in centred)
        return (a*a + b*b) * 2 / (len(samples) * energy)

    rate = max((i / 50 for i in range(50, 1001)), key=power)
    if power(rate) < 0.45:
        raise ValueError("No stable tremolo rate across all six strokes")
    # Ghostnote's tremolo sweeps from unity down to 1 - depth (ADR-0426).
    low, *_, high = statistics.quantiles((x for _, x in samples), n=50)
    return dict(rate=rate, depth=round(100 * (1 - low / high), 2))


def tremolo(off, on):
    samples = []
    with wave.open(str(off)) as dry, wave.open(str(on)) as wet:
        rate = dry.getframerate()
        if not 8000 <= rate <= 192000:
            raise ValueError("Expected 8–192 kHz PCM")
        for i in range(6):
            pair = [rse_effects.read_channels(s, rate) for s in (dry, wet)]
            # Compare 10 ms windows after the pick and before note-off.
            for j in range(5, 45):
                a, b = rate*j//100, rate*(j+1)//100
                before, after = [sum(x*x for side in sides for x in side[a:b]) / len(sides)
                                 for sides in pair]
                if before < 1e-10 * (b-a):
                    raise ValueError("Insufficient signal for tremolo measurement")
                samples.append((i + (j + 0.5) / 100, math.sqrt(after / before)))
    return modulation(samples)


def check_notes(notes):
    velocities = (48, 48, 80, 80, 96, 96)
    if len(notes) != 6:
        raise ValueError("Expected six notes")
    for i, n in enumerate(notes):
        if (n["track"], n["key"], n["string"], n["velocity"], n["start"], n["end"]) != (
                0, 64, 1 + i % 2, velocities[i], i, i + 0.5):
            raise ValueError("Use the original six E4 strokes at 120 bpm")


def check_response(notes):
    for side in ("reference", "candidate"):
        if all(abs(value) < 0.01 for n in notes for value in n[side].values()):
            raise ValueError(f"No measurable effect on the {side} side. Check bypass and routing")


def correction(report, level):
    """Use one output trim for all velocities. Leave room for further editing."""
    if len(report["notes"]) != 6:
        raise ValueError("Expected three dynamics on two strings")
    trim = -statistics.median(n["delta"]["gainDb"] for n in report["notes"])
    return round(max(-12, -24 - level, min(12, 24 - level, trim)), 2)


def cost(report, trim, reverb=False):
    errors = [n["delta"] for n in report["notes"]]
    return statistics.mean(abs(d["gainDb"] + trim) + abs(d["brightnessDb"])
                           + (abs(d["tailDb"]) if reverb else 0) for d in errors)


def modulation_error(target, actual):
    return abs(target["rate"] - actual["rate"]) + abs(target["depth"] - actual["depth"]) / 100


def cli(*args):
    runner = Path(__file__).with_name("ghostnote.py")
    run = subprocess.run([sys.executable, runner, "cli", "--", "--json", *args],
                         env=ghostnote.build_env(), stdout=subprocess.PIPE)
    line = next((line for line in run.stdout.splitlines() if line.startswith(b"{")), None)
    if run.returncode or not line:
        raise ValueError(f"{args[0]} failed: {run.stdout.decode('utf-8', 'replace')[-600:]}")
    return json.loads(line)


def calibrate(score, instrument, reference_off, reference_on, candidate_off, destination):
    """The input score is the original six E4 strokes with one pedal or combo."""
    check_notes(cli("sequence", score, "--notes")["notes"])
    with wave.open(str(reference_off), "rb") as stream:
        rate = stream.getframerate()
        if not 8000 <= rate <= 192000:
            raise ValueError("Expected 8–192 kHz PCM")
    tracks = cli("rigs", score)["tracks"]
    if len(tracks) != 1 or tracks[0]["track"] != 0 or len(tracks[0]["rigs"]) != 1:
        raise ValueError("Use one rig on the first track")
    rig = tracks[0]["rigs"][0]
    blocks = rig["blocks"]
    if tracks[0]["changes"] or any(b["bypassed"] for b in blocks):
        raise ValueError("Use a single active rig without changes")
    kinds = [b["kind"] for b in blocks]
    if kinds not in (["overdrive"], ["tremolo"], ["amp", "cabinet"], ["amp", "cabinet", "reverb"]):
        raise ValueError("Use a single overdrive, tremolo or combo with optional reverb")
    destination.mkdir(parents=True, exist_ok=False)
    source = destination / "source.ghost"
    cli("import", score, "--out", source)

    def audition(label, settings):
        song, wav = destination / f"{label}.ghost", destination / f"{label}.wav"
        steps = [f'rig-rename 0 {rig["id"]} Calibrated {kinds[0]}']
        for key, value in settings.items():
            block = blocks[-1] if key == "mix" else blocks[0]
            if value != block["values"][key]:
                steps.append(f'block-set 0 {rig["id"]} {block["id"]} {key} {value}')
        cli("edit", "--in", source, "--out", song, *steps)
        render = cli("render-audio", song, "--sample-rate", str(rate), "--format", "wav24",
                     "--no-dither", "--no-master", "--no-recording", "--sfz", instrument, "--out", wav,
                     "--force")
        if len(render["tracks"]) != 1:
            raise ValueError("Expected one track")
        if render["truePeak"] >= 1 or any(render["tracks"][0]["rigClips"].values()):
            return None
        report = rse_effects.compare(reference_off, reference_on, candidate_off, wav)
        check_response(report["notes"])
        if kinds == ["tremolo"]:
            report["modulation"] = tremolo(candidate_off, wav)
        return report

    before = audition("baseline", {})
    if before is None:
        raise ValueError("The baseline clips. Lower the input gain and repeat both measurements")
    if kinds == ["tremolo"]:
        settings = tremolo(reference_off, reference_on)

        def distance(report):
            return modulation_error(settings, report["modulation"])
    else:
        settings = fit_tone(blocks, audition, before)

        def distance(report):
            return cost(report, 0, reverb="reverb" in kinds)

    after = audition("selected", settings)
    if after is None or distance(after) >= distance(before):
        raise ValueError("No verified improvement. Keep the original rig")
    result = dict(settings=settings, costBefore=distance(before), costAfter=distance(after),
                  before=before, after=after)
    (destination / "response.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
    return cli("rig-save", destination / "selected.ghost", "0", str(rig["id"]), destination / "selected.ghostrig",
               "--force")


def fit_tone(blocks, audition, before):
    """Search one control at a time, keeping the other imported knobs in place."""
    reverb = blocks[-1]["kind"] == "reverb"
    if blocks[0]["kind"] == "overdrive":
        knobs = {"tone": [-100, -50, 0, 50, 100]}
        output = "level"
    else:
        knobs = {"gain": [0, 25, 50, 75, 100]}
        if reverb:
            knobs["mix"] = [5, 15, 25, 40, 50]
        output = "master"
    level = blocks[0]["values"][output]
    trim = correction(before, level)
    best = cost(before, trim, reverb)
    settings = {}
    for knob, values in knobs.items():
        original = (blocks[-1] if knob == "mix" else blocks[0])["values"][knob]
        for pos in values:
            if pos == original:
                continue
            trial = {**settings, knob: pos}
            report = audition(f"{knob}-{pos}", trial)
            if report is None:
                continue
            adjustment = correction(report, level)
            error = cost(report, adjustment, reverb)
            if error < best:
                best, trim, settings = error, adjustment, trial
    settings[output] = round(level + trim, 2)
    return settings


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("score", "instrument", "reference_off", "reference_on", "candidate_off", "destination"):
        parser.add_argument(name, type=lambda s: Path(s).resolve())
    try:
        print(json.dumps(calibrate(**vars(parser.parse_args())), indent=2))
    except (OSError, EOFError, wave.Error, ValueError, KeyError) as error:
        parser.error(str(error))
