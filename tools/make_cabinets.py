#!/usr/bin/env python3
# SPDX-License-Identifier: CC0-1.0
"""Designs the cabinets that come with Ghostnote (ADR-0436).

These are DESIGNED impulse responses, not measurements of any speaker, cabinet
or microphone: a chain of filters that gives the broad shape a guitar or bass
cabinet has, for a player with no responses of their own. Everything is
deterministic (no random numbers); the parameters of each cabinet are the table
CABINETS below, and are written beside the files in `cabinets.json`.

What is modelled, in the order it is applied to a unit impulse:

  * the speaker's free-air resonance: a bell at `resonance` Hz;
  * the cabinet's low end: a second-order high-pass at `low_cut` Hz (a closed
    back keeps its bass and bumps it, an open back lets it go earlier);
  * the cone's break-up: a fourth-order low-pass at `high_cut` Hz, with a
    presence bell at `presence` Hz and two narrow notches where the cone stops
    moving as one piece;
  * the cabinet's walls: two narrow modes at low level;
  * the drivers: with several, their copies reach the microphone at slightly
    different times, a shallow comb of `drivers` taps, each weaker and duller, over `spread`
    milliseconds;
  * the microphone: its distance in centimetres adds the proximity bass lift
    near the cone and a reflection off the baffle, and its offset from the
    cone's centre dulls the top as it moves off the axis.

Usage: py tools/make_cabinets.py  (writes src/core/assets/cabinets/)
"""
import json
import math
import struct
import wave
from pathlib import Path

RATE = 48000
DRIVER_DELAYS = (0.0, 1.0, 1.7, 2.9)  # in units of the cabinet's spread
DRIVER_GAINS = (1.0, 0.75, 0.65, 0.5)
LENGTH = 3840  # 80 ms
OUT = Path(__file__).resolve().parent.parent / "src" / "core" / "assets" / "cabinets"

# name: title, description, and the parameters of the design.
CABINETS = {
    "1x12-closed": dict(
        title="1x12 closed", kind="guitar",
        description="One 12-inch speaker in a closed box: tight low end with a bump, lively top.",
        resonance=115, resonance_gain=4.0, low_cut=85, high_cut=5200, presence=2800,
        presence_gain=4.5, walls=(230, 360), drivers=1, spread=0.0, distance=5, offset=1.5),
    "1x12-open": dict(
        title="1x12 open", kind="guitar",
        description="One 12-inch speaker in an open-backed combo: less bass, airy and bright.",
        resonance=130, resonance_gain=2.5, low_cut=125, high_cut=5600, presence=3200,
        presence_gain=4.0, walls=(190, 310), drivers=1, spread=0.0, distance=8, offset=1.0),
    "2x12-closed": dict(
        title="2x12 closed", kind="guitar",
        description="Two 12-inch speakers in a closed box: fuller and wider than a single one.",
        resonance=105, resonance_gain=4.0, low_cut=78, high_cut=5000, presence=2600,
        presence_gain=4.5, walls=(210, 340), drivers=2, spread=0.22, distance=6, offset=2.0),
    "2x12-open": dict(
        title="2x12 open", kind="guitar",
        description="Two 12-inch speakers in an open back: open and chimey, with some body.",
        resonance=118, resonance_gain=3.0, low_cut=110, high_cut=5400, presence=3000,
        presence_gain=4.0, walls=(180, 290), drivers=2, spread=0.20, distance=9, offset=1.5),
    "4x12-closed": dict(
        title="4x12 closed", kind="guitar",
        description="Four 12-inch speakers in a closed stack: deep and dark with a firm midrange.",
        resonance=95, resonance_gain=5.0, low_cut=68, high_cut=4700, presence=2400,
        presence_gain=5.0, walls=(170, 270), drivers=4, spread=0.32, distance=10, offset=3.0),
    "4x12-open": dict(
        title="4x12 open", kind="guitar",
        description="Four 12-inch speakers in an open-backed stack: big and airy, less boom.",
        resonance=100, resonance_gain=3.5, low_cut=92, high_cut=5000, presence=2700,
        presence_gain=4.0, walls=(160, 250), drivers=4, spread=0.30, distance=12, offset=2.5),
    "bass-4x10": dict(
        title="Bass 4x10", kind="bass",
        description="A bass cabinet of four 10-inch speakers: low end down to 45 Hz and a clear top.",
        resonance=62, resonance_gain=3.5, low_cut=42, high_cut=6200, presence=3800,
        presence_gain=3.0, walls=(140, 220), drivers=4, spread=0.25, distance=7, offset=1.0),
}


def biquad(b0, b1, b2, a0, a1, a2):
    return (b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0)


def highpass(freq, q=0.7071):
    w = 2 * math.pi * freq / RATE
    a = math.sin(w) / (2 * q)
    c = math.cos(w)
    return biquad((1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + a, -2 * c, 1 - a)


def lowpass(freq, q=0.7071):
    w = 2 * math.pi * freq / RATE
    a = math.sin(w) / (2 * q)
    c = math.cos(w)
    return biquad((1 - c) / 2, 1 - c, (1 - c) / 2, 1 + a, -2 * c, 1 - a)


def bell(freq, gain_db, q):
    w = 2 * math.pi * freq / RATE
    a = math.sin(w) / (2 * q)
    c = math.cos(w)
    g = 10 ** (gain_db / 40)
    return biquad(1 + a * g, -2 * c, 1 - a * g, 1 + a / g, -2 * c, 1 - a / g)


def low_shelf(freq, gain_db):
    w = 2 * math.pi * freq / RATE
    c, s = math.cos(w), math.sin(w)
    g = 10 ** (gain_db / 40)
    a = s / 2 * math.sqrt(2)
    sq = 2 * math.sqrt(g) * a
    return biquad(g * ((g + 1) - (g - 1) * c + sq), 2 * g * ((g - 1) - (g + 1) * c),
                  g * ((g + 1) - (g - 1) * c - sq), (g + 1) + (g - 1) * c + sq,
                  -2 * ((g - 1) + (g + 1) * c), (g + 1) + (g - 1) * c - sq)


def run(signal, coefficients):
    b0, b1, b2, a1, a2 = coefficients
    x1 = x2 = y1 = y2 = 0.0
    out = []
    for x in signal:
        y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2
        out.append(y)
        x2, x1, y2, y1 = x1, x, y1, y
    return out


def design(p):
    signal = [0.0] * LENGTH
    signal[0] = 1.0
    chain = [bell(p["resonance"], p["resonance_gain"], 1.6), highpass(p["low_cut"]),
             highpass(p["low_cut"] * 0.6, 0.55)]
    # The cone: a fourth-order low-pass, the presence, and where it breaks up.
    cut = p["high_cut"] * (1.0 - 0.012 * p["offset"])  # off axis, the top goes sooner
    chain += [lowpass(cut, 0.6), lowpass(cut, 1.1), bell(p["presence"], p["presence_gain"], 1.4),
              bell(p["presence"] * 1.55, -3.0, 5.0), bell(p["presence"] * 2.1, -4.0, 6.0)]
    # The walls: two narrow modes at low level.
    chain += [bell(freq, 1.5, 9.0) for freq in p["walls"]]
    # Close to the cone the bass rises.
    chain.append(low_shelf(180, 3.0 * math.exp(-p["distance"] / 8.0)))
    for stage in chain:
        signal = run(signal, stage)
    # The drivers: copies a little apart in time, each further one a little
    # weaker and duller, so that the comb between them is shallow.
    if p["drivers"] > 1:
        mixed = [0.0] * LENGTH
        total = 0.0
        for k in range(p["drivers"]):
            delay = round(DRIVER_DELAYS[k] * p["spread"] * RATE / 1000.0)
            copy = run(signal, lowpass(p["high_cut"] * (1.0 - 0.09 * k), 0.7)) if k else signal
            for i in range(LENGTH - delay):
                mixed[i + delay] += DRIVER_GAINS[k] * copy[i]
            total += DRIVER_GAINS[k]
        signal = [m / total for m in mixed]
    # The baffle's reflection, later the further the microphone.
    delay = round(2 * p["distance"] / 34.3 * RATE / 100.0)
    gain = 0.18 * math.exp(-p["distance"] / 14.0)
    reflection = run([0.0] * delay + signal[:LENGTH - delay], lowpass(3500))
    signal = [s - gain * r for s, r in zip(signal, reflection)]
    # A fade at the end, so that the file ends in silence; then a fixed level.
    fade = round(0.008 * RATE)
    for i in range(fade):
        signal[LENGTH - 1 - i] *= i / fade
    peak = max(abs(s) for s in signal)
    return [0.5 * s / peak for s in signal]


def write(path, signal):
    with wave.open(str(path), "wb") as out:
        out.setnchannels(1)
        out.setsampwidth(3)
        out.setframerate(RATE)
        data = bytearray()
        for s in signal:
            value = max(-8388608, min(8388607, round(s * 8388607)))
            data += struct.pack("<i", value)[:3]
        out.writeframes(bytes(data))


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    manifest = {"licence": "CC0-1.0", "author": "Ghostnote contributors", "rate": RATE,
                "frames": LENGTH,
                "note": "Designed responses, not measurements of any speaker, cabinet or microphone.",
                "cabinets": []}
    for name, params in CABINETS.items():
        write(OUT / f"{name}.wav", design(params))
        entry = {"name": name}
        entry.update({k: list(v) if isinstance(v, tuple) else v for k, v in params.items()})
        manifest["cabinets"].append(entry)
        print(f"wrote {name}.wav")
    (OUT / "cabinets.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
