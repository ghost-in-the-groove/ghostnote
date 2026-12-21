# SPDX-License-Identifier: AGPL-3.0-or-later
"""Compare the six isolated E4 attacks in dry.gp against repeat WAV exports."""

import argparse
import json
import math
import statistics
import struct
import wave
from contextlib import ExitStack
from pathlib import Path

# Proposed tolerances in ms, ms, dB and cents (ADR-0467).
LIMITS = {"onset": 5, "end": 20, "level": 1, "pitch": 5}


def pitch_cents(samples, rate, start):
    """Estimate the E4 fundamental from periodicity over the sustained part."""
    step = max(1, rate // 10000)
    section = samples[start + rate // 20:start + rate // 5:step]
    slow_rate = rate / step
    length = len(section) - int(slow_rate / 180) - 1
    if length < 100:
        return None
    original = section[:length]
    energy = sum(x*x for x in original)
    if not energy:
        return None
    correlations = []
    for lag in range(int(slow_rate / 550), int(slow_rate / 180) + 1):
        shifted = section[lag:lag + length]
        denominator = math.sqrt(energy * sum(y*y for y in shifted))
        correlations.append(sum(x*y for x, y in zip(original, shifted)) / denominator if denominator else 0)
    for i in range(1, len(correlations) - 1):
        left, centre, right = correlations[i-1:i+2]
        if centre > 0.7 and left < centre >= right:
            lag = int(slow_rate / 550) + i + (left - right) / (2 * (left - 2*centre + right))
            return 1200 * math.log2((slow_rate / lag) / 329.6275569)
    return None


def stroke(stream):
    rate, width, channels = stream.getframerate(), stream.getsampwidth(), stream.getnchannels()
    if not 8000 <= rate <= 192000 or channels not in (1, 2) or width not in (2, 3, 4):
        raise ValueError("Expected 16, 24 or 32-bit mono or stereo PCM at 8-192 kHz")
    raw = stream.readframes(rate)
    if len(raw) != rate * width * channels:
        raise ValueError("Incomplete dry score, include the final rest")
    if width == 3:
        values = [int.from_bytes(raw[i:i+3], "little", signed=True) for i in range(0, len(raw), 3)]
    else:
        values = [v for v, in struct.iter_unpack("<h" if width == 2 else "<i", raw)]
    # The stronger channel supplies timing and pitch, both contribute to level.
    sides = [values[i::channels] for i in range(channels)]
    energies = [sum(x*x for x in side) for side in sides]
    samples = sides[energies.index(max(energies))]
    scale = 1 << (8 * width - 1)
    peak = max(map(abs, samples))
    if peak < scale * 0.0001:
        return None
    threshold = peak * 0.03
    start = next(i for i, v in enumerate(samples) if abs(v) >= threshold)
    end = rate - next(i for i, v in enumerate(reversed(samples)) if abs(v) >= threshold)
    return dict(onset=1000 * start / rate, end=1000 * end / rate,
                level=10 * math.log10(sum(energies) / (channels * rate * scale**2)),
                pitch=pitch_cents(samples, rate, start))


def compare(references, candidate, count=6):
    if not 1 <= len(references) <= 16:
        raise ValueError("Supply one to sixteen reference WAV files")
    notes = []
    with ExitStack() as stack:
        streams = [stack.enter_context(wave.open(str(path), "rb")) for path in [*references, candidate]]
        if len({s.getframerate() for s in streams}) != 1:
            raise ValueError("Use the same sample rate for all renders")
        for index in range(count):
            *baseline, actual = [stroke(stream) for stream in streams]
            if any(item is None for item in baseline):
                raise ValueError(f"Silent reference at stroke {index + 1}")
            issues, spread, delta = [], {}, {}
            for key, limit in LIMITS.items():
                values = [item[key] for item in baseline]
                if None in values or (actual and actual[key] is None):
                    issues.append("unmeasured-" + key)
                    continue
                spread[key] = round(max(values) - min(values), 3)
                if actual:
                    difference = actual[key] - statistics.median(values)
                    delta[key] = round(difference, 3)
                    if abs(difference) > limit:
                        issues.append(key)
            notes.append(dict(track=1, measure=index // 2 + 1, note=index % 2 + 1,
                              string=1 + index % 2, delta=delta, referenceSpread=spread,
                              issues=issues if actual else ["missing"]))
    return dict(score="dry.gp", references=len(references), limits=LIMITS, notes=notes)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("references", nargs="+", type=Path)
    args = parser.parse_args()
    try:
        result = compare(args.references, args.candidate)
    except (OSError, EOFError, wave.Error, ValueError) as error:
        parser.error(str(error))
    print(json.dumps(result, indent=2, allow_nan=False))
    return int(any(note["issues"] for note in result["notes"]))


if __name__ == "__main__":
    raise SystemExit(main())
