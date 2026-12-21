# SPDX-License-Identifier: AGPL-3.0-or-later
"""Compare a single effect against bypass on six isolated, half-second notes."""

import argparse
import json
import math
import struct
import wave
from contextlib import ExitStack
from pathlib import Path


def measure(sides, rate):
    """Mean-square level, high-frequency emphasis and tail relative to the played note."""
    half = rate // 2
    energy = sum(x*x for side in sides for x in side[:half])
    power = energy / (half * len(sides))
    if power < 1e-10:
        raise ValueError("Missing or silent attack")
    # First differences weight higher frequencies more strongly. Use the same
    # sample rate on both engines. Never subtract one channel from the other.
    high = sum((side[i] - side[i-1])**2 for side in sides for i in range(1, half))
    tail = sum(x*x for side in sides for x in side[half:])
    return dict(gainDb=10 * math.log10(power),
                brightnessDb=10 * math.log10(max(1e-10, high / energy)),
                tailDb=10 * math.log10(max(1e-10, tail / energy)))


def change(before, after):
    return {key: after[key] - before[key] for key in before}


def read_channels(stream, rate):
    channels = stream.getnchannels()
    width = stream.getsampwidth()
    if channels not in (1, 2) or width not in (2, 3, 4) or rate != stream.getframerate():
        raise ValueError("Use mono or stereo integer PCM at the same sample rate")
    data = stream.readframes(rate)
    if len(data) != rate * channels * width:
        raise ValueError("Include all six notes and their rests")
    scale = 1 << (width * 8 - 1)
    if width == 3:
        samples = [int.from_bytes(data[i:i+3], "little", signed=True) / scale for i in range(0, len(data), 3)]
    else:
        samples = [v / scale for v, in struct.iter_unpack("<h" if width == 2 else "<i", data)]
    return [samples[i::channels] for i in range(channels)]


def compare(reference_bypass, reference_on, candidate_bypass, candidate_on):
    with ExitStack() as stack:
        streams = [stack.enter_context(wave.open(str(path), "rb"))
                   for path in (reference_bypass, reference_on, candidate_bypass, candidate_on)]
        rate = streams[0].getframerate()
        if not 8000 <= rate <= 192000:
            raise ValueError("Use a sample rate between 8 and 192 kHz")
        notes = []
        for i in range(6):
            a, b, c, d = (measure(read_channels(s, rate), rate) for s in streams)
            ref, actual = change(a, b), change(c, d)
            notes.append(dict(measure=i // 2 + 1, string=i % 2 + 1, reference=ref, candidate=actual,
                              delta=change(ref, actual)))
        return dict(sampleRate=rate, notes=notes)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("reference_bypass", "reference_on", "candidate_bypass", "candidate_on"):
        parser.add_argument(name, type=Path)
    try:
        print(json.dumps(compare(**vars(parser.parse_args())), indent=2, allow_nan=False))
    except (OSError, EOFError, wave.Error, ValueError) as error:
        parser.error(str(error))
